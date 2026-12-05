#include "app_cloud.h"
#include "cloud_config.h"
#include "esp8266.h"
#include "usart3.h"           /* 初始化 PB10/PB11 的 AF7 复用，115200 8N1 */
#include "usart1.h"           /* 在 SLCAN 镜像口打印 #MQTT 跟踪 */
#include "sysmon.h"
#include "applog.h"
#include "app_alarm.h"         /* G8：下行命令会修改阈值 */
#include "app_blackbox.h"
#include "j1939.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* 巴法云 MQTT（3.1.1, QoS0）
 * 连接参数：client_id = 私钥(UID)，用户名/密码留空（官方方式一）。
 * 推送：发布到 "<topic>/set"，所有订阅该主题的客户端都能收到；
 *       "/up" 只更新云端存储不推送，本终端用 /set。
 * 保活：60 s 内无任何数据会断开，这里每 25 s 发一次 PINGREQ。      */

#define MQTT_MAX_PKT   160u

/* 对外可见的状态：0=未配置/等模块 1=连接中 2=在线（MQTT 已连） */
#define CLOUD_ST_IDLE       0u
#define CLOUD_ST_CONNECTING 1u
#define CLOUD_ST_ONLINE     2u

/* 错误码（OLED 网络行显示 "无信号 E<n>"）：
   1=模块无应答 2=WiFi 连不上 3=TCP 连不上巴法云 4=MQTT 被拒/无 CONNACK */
static uint8_t s_mqtt_ok;
static uint8_t s_state_pub;
static uint8_t s_err;
/* 缓存的 AT+CIPDOMAIN 解析结果。手机热点可能给模块分配一个用不了的 DNS
   服务器，而按原始 IP 建 TCP 是通的，所以第一次成功解析的 IP 会复用；
   连续三次 TCP 失败后再丢弃它。                                        */
static char    s_bemfa_ip[20];

uint8_t app_cloud_ok(void)
{
    return s_mqtt_ok;
}

uint8_t app_cloud_state(void)
{
    return s_state_pub;
}

uint8_t app_cloud_err(void)
{
    return s_err;
}

/* ---------------- MQTT 编码 ---------------- */

/* remaining length 变长整数（我们的包 <128 字节，但按规范写全） */
static uint16_t put_len(uint8_t *p, uint32_t len)
{
    uint16_t n = 0;

    do
    {
        uint8_t d = (uint8_t)(len % 128u);
        len /= 128u;
        if (len > 0u) d |= 0x80u;
        p[n++] = d;
    } while (len > 0u);

    return n;
}

static uint16_t build_connect(uint8_t *p, const char *client_id)
{
    uint16_t idlen = (uint16_t)strlen(client_id);
    uint16_t i = 0;
    uint16_t n;

    p[i++] = 0x10u;                       /* CONNECT 报文 */
    n = put_len(&p[i], (uint32_t)(10u + 2u + idlen));
    i = (uint16_t)(i + n);

    p[i++] = 0x00u; p[i++] = 0x04u;       /* 协议名长度 */
    p[i++] = 'M'; p[i++] = 'Q'; p[i++] = 'T'; p[i++] = 'T';
    p[i++] = 0x04u;                       /* 协议版本 3.1.1 */
    p[i++] = 0x02u;                       /* 清理会话 */
    p[i++] = 0x00u; p[i++] = 0x3Cu;       /* 心跳 60 s */

    p[i++] = (uint8_t)(idlen >> 8);
    p[i++] = (uint8_t)(idlen & 0xFFu);
    memcpy(&p[i], client_id, idlen);
    i = (uint16_t)(i + idlen);

    return i;
}

static uint16_t build_subscribe(uint8_t *p, const char *topic, uint16_t packet_id)
{
    uint16_t tlen = (uint16_t)strlen(topic);
    uint16_t i = 0;
    uint16_t n;

    p[i++] = 0x82u;                       /* SUBSCRIBE，固定报头 QoS1 */
    n = put_len(&p[i], (uint32_t)(2u + 2u + tlen + 1u));
    i = (uint16_t)(i + n);

    p[i++] = (uint8_t)(packet_id >> 8);
    p[i++] = (uint8_t)(packet_id & 0xFFu);
    p[i++] = (uint8_t)(tlen >> 8);
    p[i++] = (uint8_t)(tlen & 0xFFu);
    memcpy(&p[i], topic, tlen);
    i = (uint16_t)(i + tlen);
    p[i++] = 0x00u;                       /* 请求的 QoS 为 0 */

    return i;
}

static uint16_t build_publish(uint8_t *p, const char *topic, const char *payload)
{
    uint16_t tlen = (uint16_t)strlen(topic);
    uint16_t plen = (uint16_t)strlen(payload);
    uint16_t i = 0;
    uint16_t n;

    p[i++] = 0x30u;                       /* PUBLISH，QoS0 */
    n = put_len(&p[i], (uint32_t)(2u + tlen + plen));
    i = (uint16_t)(i + n);

    p[i++] = (uint8_t)(tlen >> 8);
    p[i++] = (uint8_t)(tlen & 0xFFu);
    memcpy(&p[i], topic, tlen);
    i = (uint16_t)(i + tlen);

    memcpy(&p[i], payload, plen);
    i = (uint16_t)(i + plen);

    return i;
}

/* ---------------- 下行命令解析（G8） ----------------------------
 * 最简的 "key":value 扫描器，够用来处理 {"spd_warn":70} 这类命令。
 * 不用 JSON 库、不动态分配内存、不递归。
 * 找不到键时返回 dflt。
 */
/* G8 诊断：downlink 计数与最近一次解析到的水温阈值 */
static uint16_t s_dl_count;
static int16_t  s_dl_clt = -1;

static int16_t json_int(const char *s, const char *key, int16_t dflt)
{
    char        pat[16];
    uint8_t     i;
    const char *p;

    for (i = 0u; (key[i] != '\0') && (i < 14u); i++) pat[i] = key[i];
    pat[i] = '\0';

    for (p = s; *p != '\0'; p++)
    {
        uint8_t     k;
        const char *q;
        const char *r;
        int16_t     v;
        uint8_t     neg;

        if (*p != '"') continue;

        k = 0u;
        q = p + 1;
        while ((pat[k] != '\0') && (q[k] == pat[k])) k++;
        if ((pat[k] != '\0') || (q[k] != '"')) continue;

        r = q + k + 1;
        while (*r == ' ') r++;
        if (*r != ':') continue;
        r++;
        while (*r == ' ') r++;

        neg = 0u;
        if (*r == '-')
        {
            neg = 1u;
            r++;
        }
        if ((*r < '0') || (*r > '9')) continue;

        v = 0;
        while ((*r >= '0') && (*r <= '9'))
        {
            v = (int16_t)(v * 10 + (int16_t)(*r - '0'));
            r++;
        }
        return (neg != 0u) ? (int16_t)-v : v;
    }
    return dflt;
}

/* AT 模块把整个 MQTT PUBLISH 包放在 "+IPD" 里：固定报头 + 主题长度
   （其中含 0x00）+ 主题 + JSON 负载。按普通 C 字符串扫描会在这个 0x00
   处停下，所以先定位 JSON 对象。                                        */
static const char *find_json(const char *buf, uint16_t n)
{
    uint16_t i = n;

    while (i > 0u)
    {
        i--;
        if (buf[i] == '{') return &buf[i];
    }
    return 0;
}

/* 应用一条下行命令；未出现的键保持当前值。 */
static void cloud_apply_cmd(const char *pkt, uint16_t n)
{
    const char *js = find_json(pkt, n);
    int16_t notice;
    int16_t warn;
    int16_t clt;
    int16_t roll;

    if (js == 0) return;

    notice = json_int(js, "spd_notice",  -1);
    warn   = json_int(js, "spd_warn",    -1);
    clt    = json_int(js, "clt_notice",  -1);
    roll   = json_int(js, "roll_notice", -1);

    s_dl_clt = clt;

    app_alarm_set_speed(notice, warn);
    app_alarm_set_coolant(clt);
    app_alarm_set_roll(roll);
    app_blackbox_log_threshold(BB_SRC_CLOUD);

    usart1_puts("#DOWN ");
    usart1_puts(js);
    usart1_puts("\r\n");
}

/* ---------------- JSON 遥测 ---------------- */

static void fmt_angle(char *dst, int16_t d10)
{
    int16_t w = (int16_t)(d10 / 10);
    int16_t f = (int16_t)(d10 % 10);

    if (f < 0) f = (int16_t)-f;
    if ((d10 < 0) && (w == 0))
    {
        sprintf(dst, "-0.%d", f);
    }
    else
    {
        sprintf(dst, "%d.%d", w, f);
    }
}

static void build_json(char *out, uint16_t max)
{
    j1939_input_t in;
    char roll[8], pitch[8];

    j1939_get_input(&in);
    fmt_angle(roll, in.roll_d10);
    fmt_angle(pitch, in.pitch_d10);

    sprintf(out,
            "{\"spd\":%d,\"clt\":%d,\"amb\":%d,\"hum\":%d,"
            "\"roll\":%s,\"pitch\":%s,\"alm\":%d,\"st\":%d,"
            "\"sn\":%d,\"sw\":%d,\"cw\":%d,"
            "\"dl\":%d,\"dc\":%d}",
            (int)(in.speed_x256 / 256u),
            (int)in.coolant_c,
            (int)in.ambient_c,
            (int)in.humidity_pct,
            roll, pitch,
            (int)in.alarm_level,
            (int)in.status_bits,
            (int)app_alarm_speed_notice(),
            (int)app_alarm_speed_warn(),
            (int)app_alarm_coolant_notice(),
            (int)s_dl_count,
            (int)s_dl_clt);
    (void)max;
}

/* ---------------- 状态机 ---------------- */

typedef enum
{
    CLOUD_PROBE = 0,      /* 等模块回应 AT                          */
    CLOUD_WIFI,           /* 连接热点                               */
    CLOUD_TCP,            /* 建立到服务器的 TCP 链路                */
    CLOUD_RUN             /* 发布 + 保活                            */
} cloud_state_t;

static uint8_t cfg_ready(void)
{
    return (uint8_t)((strlen(CFG_WIFI_SSID) > 0u) &&
                     (strlen(CFG_WIFI_PASS) > 0u) &&
                     (strlen(CFG_BEMFA_UID) > 0u) &&
                     (strlen(CFG_BEMFA_TOPIC) > 0u));
}

/* 看门狗监控（sysmon.c）要求每个 500 ms 窗口内都有新的心跳。在重试
   路径上直接 vTaskDelay(5000) 会被判成任务饿死，把系统卡在 IWDG 复位
   循环里，所以每次长延时都切成小片，并在每片之间喂一次心跳。           */
static void cloud_pause(uint32_t ms)
{
    while (ms > 0u)
    {
        const uint32_t step = (ms > 200u) ? 200u : ms;

        sysmon_heartbeat(SYSMON_TASK_CLOUD);
        vTaskDelay(pdMS_TO_TICKS(step));
        ms -= step;
    }
}

static void cloud_task(void *param)
{
    static char     topic[64];
    static char     payload[160];
    uint8_t         pkt[MQTT_MAX_PKT];
    uint16_t        n;
    cloud_state_t   state = CLOUD_PROBE;
    uint32_t        last_pub = 0;
    uint32_t        last_ping = 0;
    uint8_t         tcp_fail = 0;
    uint8_t         configured;
    char            ver[64];

    (void)param;

    /* USART3 原本在任何地方都没初始化：链接 map 甚至报出
       "Removing usart3.o(i.usart3_init)"，因为没有任何代码引用它，结果
       CR1 一直是 0，ESP8266 一个字节都收不到——每次探测都以 E1 结束。
       所以要在第一次发 AT 之前先把串口初始化好。                        */
    usart3_init(ESP_AT_BAUD);

    esp8266_set_trace(1);          /* 在 SLCAN 镜像口输出 #AT-FAIL */

    configured = cfg_ready();

    if (configured)
    {
        sprintf(topic, "%s/set", CFG_BEMFA_TOPIC);
    }

    /* 启动时探测一次模块：可验证接线 / 波特率 / J10 跳线 */
    if (esp8266_probe(ver, sizeof(ver)) != 0u)
    {
        applog(APPLOG_E_CLOUD, "esp");
    }
    else
    {
        applog(APPLOG_E_CLOUD, "noat");
    }

    for (;;)
    {
        sysmon_heartbeat(SYSMON_TASK_CLOUD);

        if (!configured)
        {
            /* 还没配置，无需联网：让模块保持安静，任务继续活着 */
            cloud_pause(2000u);
            continue;
        }

        switch (state)
        {
        case CLOUD_PROBE:
            s_state_pub = CLOUD_ST_CONNECTING;
            if (esp8266_probe(ver, sizeof(ver)) != 0u)
            {
                s_err = 0;
                state = CLOUD_WIFI;
            }
            else
            {
                s_err = 1;                     /* 没有 AT 应答 */
                cloud_pause(5000u);
            }
            break;

        case CLOUD_WIFI:
            s_mqtt_ok   = 0;
            s_state_pub = CLOUD_ST_CONNECTING;
            if (esp8266_init(CFG_WIFI_SSID, CFG_WIFI_PASS) != 0u)
            {
                tcp_fail = 0;
                s_err    = 0;
                state    = CLOUD_TCP;
            }
            else
            {
                s_err = 2;                     /* WiFi 连接失败 */
                cloud_pause(5000u);                /* 稍后重试 */
            }
            break;

        case CLOUD_TCP:
        {
            char resp[64];
            const char *target;

            s_mqtt_ok   = 0;
            s_state_pub = CLOUD_ST_CONNECTING;

            /* CIPSTART 之前先确保模块上没有残留的旧连接 */
            esp8266_tcp_close();

            /* 只解析一次，之后都按 IP 连接：CWJAP 成功但 CIPSTART 一直
               失败时，热点分配的 DNS 通常是元凶                          */
            if (s_bemfa_ip[0] == '\0')
            {
                if (esp8266_resolve(CFG_BEMFA_HOST, s_bemfa_ip,
                                    sizeof(s_bemfa_ip)) == 0u)
                {
                    s_bemfa_ip[0] = '\0';
                }
            }

            target = (s_bemfa_ip[0] != '\0') ? s_bemfa_ip : CFG_BEMFA_HOST;

            if (esp8266_tcp_open(target, CFG_BEMFA_PORT) != 0u)
            {
                /* 发 MQTT CONNECT，然后等 CONNACK：服务器回 4 个字节
                   （0x20 0x02 0x00 0x00），AT 固件会以 "+IPD,4:..."
                   的形式转上来。UID 填错会被立刻断开 -> 变成 "CLOSED"。 */
                n = build_connect(pkt, CFG_BEMFA_UID);
                if (esp8266_tcp_send(pkt, n) != 0u)
                {
                    if (esp_wait_token("+IPD", "CLOSED", 3000u,
                                       resp, sizeof(resp)) == 1u)
                    {
                        /* 订阅自己的主题。巴法云（和大多数 MQTT 控制台
                           一样）只有设备存在有效订阅时才显示为在线——
                           只发布不订阅，控制台会一直显示 "offline"。
                           这条订阅同时也是 G8 远程阈值命令的下行通道。 */
                        n = build_subscribe(pkt, CFG_BEMFA_TOPIC, 1u);
                        esp8266_tcp_send(pkt, n);
                        n = build_subscribe(pkt, CFG_BEMFA_CMD_TOPIC, 2u);
                        esp8266_tcp_send(pkt, n);

                        esp8266_downlink_reset();  /* 丢弃残留的下行字节 */

                        s_mqtt_ok    = 1;
                        s_state_pub  = CLOUD_ST_ONLINE;
                        s_err        = 0;
                        last_pub     = 0;      /* 立即发布一次 */
                        last_ping    = (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
                        state        = CLOUD_RUN;
                    }
                    else
                    {
                        s_err = 4;             /* 没收到 CONNACK / 被拒绝 */
                        usart1_puts("#MQTT-CONNACK ");
                        usart1_puts((resp[0] != '\0') ? resp : "(timeout)");
                        usart1_puts("\r\n");
                        esp8266_tcp_close();
                        tcp_fail++;
                    }
                }
                else
                {
                    s_err = 4;                 /* CONNECT 没能发送成功 */
                    esp8266_tcp_close();
                    tcp_fail++;
                }
            }
            else
            {
                s_err = 3;                     /* CIPSTART 失败（DNS/端口） */
                tcp_fail++;
            }

            if (state == CLOUD_TCP)
            {
                /* 连续三次 TCP 失败 -> 认为 WiFi 已断开 */
                if (tcp_fail >= 3u)
                {
                    tcp_fail      = 0;
                    s_bemfa_ip[0] = '\0';      /* 强制重新解析一次 */
                    state         = CLOUD_WIFI;
                }
                cloud_pause(1000u);
            }
            break;
        }

        case CLOUD_RUN:
        {
            uint32_t now_ms = (uint32_t)(xTaskGetTickCount() / (configTICK_RATE_HZ / 1000u));
            uint32_t now_s  = now_ms / 1000u;
            char     dl[96];
            uint16_t dn;

            /* G8：取出 AT 等待期间收到的内容（+IPD 负载） */
            dn = esp8266_poll_downlink(dl, sizeof(dl));
            if (dn > 0u)
            {
                s_dl_count++;
                cloud_apply_cmd(dl, dn);
            }

            if ((now_ms - last_pub) >= CFG_PUB_PERIOD_MS)
            {
                last_pub = now_ms;
                build_json(payload, sizeof(payload));
                n = build_publish(pkt, topic, payload);
                if (esp8266_tcp_send(pkt, n) == 0u)
                {
                    s_mqtt_ok = 0;
                    s_err     = 4;
                    esp8266_tcp_close();
                    tcp_fail = 0;
                    state    = CLOUD_TCP;
                }
            }

            if ((now_s - last_ping) >= CFG_PING_PERIOD_S)
            {
                last_ping = now_s;
                pkt[0] = 0xC0u;                /* PINGREQ 报文 */
                pkt[1] = 0x00u;
                if (esp8266_tcp_send(pkt, 2u) == 0u)
                {
                    s_mqtt_ok = 0;
                    s_err     = 4;
                    esp8266_tcp_close();
                    state = CLOUD_TCP;
                }
            }

            vTaskDelay(pdMS_TO_TICKS(50));
            break;
        }

        default:
            state = CLOUD_PROBE;
            break;
        }
    }
}

void app_cloud_start(void)
{
    /* 优先级 1：遥测是秒级任务，绝不能和传感器 / 界面 / CAN 任务抢 CPU。
       与负责喂 IWDG 的 sysmon 监控任务同级。                              */
    xTaskCreate((TaskFunction_t)cloud_task,
                (const char    *)"cloud",
                (uint16_t       )512,
                (void          *)NULL,
                (UBaseType_t    )1,
                (TaskHandle_t  *)NULL);
}
