#include "esp8266.h"
#include "usart3.h"
#include "usart1.h"          /* 在 SLCAN 镜像行上输出 #AT-FAIL 追踪 */
#include "sysmon.h"          /* 长时间 AT 等待阻塞期间喂心跳 */
#include "FreeRTOS.h"
#include "task.h"

/* AT 状态机。读的是原始字节（而不是整行）：ESP8266 打印 CIPSEND 的
   提示符 '>' 时后面不带任何换行，如果按行解析，要么会阻塞、要么会把
   它丢掉。每次等待都会让调用任务休眠，绝不空转自旋，所以模块不会
   把系统其余部分饿死。                                               */

#define ESP_LINE_MAX   96u

static uint8_t s_link_up;
static uint8_t s_module_ok;
static uint8_t s_trace;

void esp8266_set_trace(uint8_t on)
{
    s_trace = on;
}

/* 按不超过 200 ms 的片段休眠，每次都喂一次看门狗心跳：监控器规定，
   若某任务的计数器在 500 ms 窗口内没有变化就判定它被饿死，而 "+++"
   退出需要 1.2 s 的静默。                                             */
static void at_idle(uint32_t ms)
{
    while (ms > 0u)
    {
        const uint32_t step = (ms > 200u) ? 200u : ms;

        sysmon_heartbeat(SYSMON_TASK_CLOUD);
        vTaskDelay(pdMS_TO_TICKS(step));
        ms -= step;
    }
}

void esp8266_set_link(uint8_t up)
{
    s_link_up = up;
}

uint8_t esp8266_link_up(void)
{
    return s_link_up;
}

uint8_t esp8266_module_ok(void)
{
    return s_module_ok;
}

/* ---------------- TCP 下行捕获（+IPD）----------------
 * 模块会把每段 TCP 载荷都转发成  +IPD,<n>:<原始字节>
 * 后面不带换行，也不管 AT 引擎当前在等什么。wait_token()
 * 反正能看到每一个字节，所以就把它们推到这里；cloud 任务
 * 每轮循环排空一次队列。生产者与消费者是同一个任务，因此
 * 不需要加锁。
 */
#define ESP_DL_RING 192u

static char     s_dl[ESP_DL_RING];
static uint16_t s_dl_head;
static uint16_t s_dl_tail;

static void dl_push(char c)
{
    uint16_t next = (uint16_t)((s_dl_head + 1u) % ESP_DL_RING);

    if (next != s_dl_tail)              /* 满了就静默丢弃 */
    {
        s_dl[s_dl_head] = c;
        s_dl_head = next;
    }
}

void esp8266_downlink_reset(void)
{
    s_dl_head = 0;
    s_dl_tail = 0;
}

uint16_t esp8266_poll_downlink(char *dst, uint16_t dst_max)
{
    static const char hdr[] = "+IPD,";
    static uint8_t  st;                 /* 0 = 头部，1 = 长度，2 = 正文 */
    static uint8_t  mi;                 /* 头部匹配索引                */
    static uint16_t len;                /* 声明的载荷长度              */
    static uint16_t got;
    uint16_t out;

    if ((dst == 0) || (dst_max < 2u)) return 0;

    /* 先把 UART 环形缓冲里已有的字节全部取走。两次发布之间没有别的
       代码读这个端口，否则一条下行命令就得多等将近一整秒，直到下一次
       AT 交互才被处理。                                                */
    for (;;)
    {
        int16_t c = usart3_getc(0u);

        if (c < 0) break;
        dl_push((char)c);
    }

    while (s_dl_tail != s_dl_head)
    {
        char c = s_dl[s_dl_tail];

        s_dl_tail = (uint16_t)((s_dl_tail + 1u) % ESP_DL_RING);

        if (st == 0u)
        {
            if (c == hdr[mi])
            {
                mi++;
                if (hdr[mi] == '\0')
                {
                    st  = 1u;
                    mi  = 0u;
                    len = 0u;
                }
            }
            else
            {
                mi = (c == '+') ? 1u : 0u;
            }
        }
        else if (st == 1u)
        {
            if ((c >= '0') && (c <= '9'))
            {
                len = (uint16_t)(len * 10u + (uint16_t)(c - '0'));
                if (len > 1024u)
                {
                    st = 0u;
                    mi = 0u;
                }
            }
            else if (c == ':')
            {
                if (len == 0u)
                {
                    st = 0u;                /* 空载荷，忽略 */
                    mi = 0u;
                }
                else
                {
                    st  = 2u;
                    got = 0u;
                }
            }
            else
            {
                st = 0u;
                mi = 0u;
            }
        }
        else
        {
            if (got < (uint16_t)(dst_max - 1u)) dst[got] = c;
            got++;
            if (got >= len)
            {
                out = (got < dst_max) ? got : (uint16_t)(dst_max - 1u);
                dst[out] = '\0';
                st = 0u;
                mi = 0u;
                return out;
            }
        }
    }
    return 0;
}

static uint8_t contains(const char *s, const char *needle)
{
    uint16_t i, j;

    for (i = 0; s[i] != '\0'; i++)
    {
        for (j = 0; needle[j] != '\0'; j++)
        {
            if (s[i + j] != needle[j]) break;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

/* 在接收到的字符流里等待 token1/token2。
   返回 1 = token1，2 = token2，0 = 超时。最后一条完整的行会被
   复制到 resp 供诊断使用。token ">" 会在字符流的任意位置匹配一个
   单独的 '>'；其它 token 则在完整的行内匹配。                        */
static uint8_t wait_token(const char *t1, const char *t2, uint16_t timeout_ms,
                          char *resp, uint16_t resp_max)
{
    char     line[ESP_LINE_MAX];
    char     last[ESP_LINE_MAX];
    char     win[12];                 /* 滑动窗口，用于原始 token 匹配 */
    uint8_t  wn = 0;
    uint16_t n = 0;
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);

    line[0] = '\0';
    last[0] = '\0';

    for (;;)
    {
        int16_t c;

        /* 一次 CWJAP 等待可能阻塞 25 s：必须在这里喂监控器心跳，
           否则看门狗会把一个本来健康的系统复位掉                 */
        sysmon_heartbeat(SYSMON_TASK_CLOUD);

        c = usart3_getc(100u);

        if (c >= 0)
        {
            dl_push((char)c);          /* 保留 TCP 载荷供 G8 下行使用 */

            /* 每个字节还会喂进一个小滑动窗口。AT 固件转发 TCP 载荷时
               格式是 "+IPD,<n>:<原始字节>"，后面没有换行，所以按行匹配
               永远看不到 MQTT CONNACK——结果每次连接都报超时。这里改成
               直接匹配原始 token。                                      */
            if (wn < 11u)
            {
                win[wn++] = (char)c;
                win[wn]   = '\0';
            }
            else
            {
                uint8_t k;
                for (k = 1; k < 11u; k++) win[k - 1u] = win[k];
                win[10] = (char)c;
                win[11] = '\0';
            }

            if ((t1 != 0) && (t1[0] != '>') && (contains(win, t1) != 0)) goto hit1;
            if ((t2 != 0) && (t2[0] != '>') && (contains(win, t2) != 0)) goto hit2;

            if (c == '>')
            {
                if ((t1 != 0) && (t1[0] == '>')) goto hit1;
            }

            if (c == '\n')
            {
                line[n] = '\0';
                if (line[0] != '\0')
                {
                    /* 记作最后一条有意义的行，供诊断使用 */
                    uint16_t k = 0;
                    while ((line[k] != '\0') && (k < (uint16_t)(ESP_LINE_MAX - 1u)))
                    {
                        last[k] = line[k];
                        k++;
                    }
                    last[k] = '\0';
                }
                n = 0;
            }
            else if (c != '\r')
            {
                if (n < (uint16_t)(ESP_LINE_MAX - 1u)) line[n++] = (char)c;
            }
        }

        if ((xTaskGetTickCount() - start) >= limit) break;
    }

    if (resp != 0 && resp_max > 0u) resp[0] = '\0';
    return 0;

hit1:
    if (resp != 0 && resp_max > 0u)
    {
        uint16_t k = 0;
        while ((last[k] != '\0') && (k < (uint16_t)(resp_max - 1u)))
        {
            resp[k] = last[k];
            k++;
        }
        resp[k] = '\0';
    }
    return 1;

hit2:
    if (resp != 0 && resp_max > 0u)
    {
        uint16_t k = 0;
        while ((last[k] != '\0') && (k < (uint16_t)(resp_max - 1u)))
        {
            resp[k] = last[k];
            k++;
        }
        resp[k] = '\0';
    }
    return 2;
}

uint8_t esp_wait_token(const char *t1, const char *t2, uint16_t timeout_ms,
                       char *resp, uint16_t resp_max)
{
    return wait_token(t1, t2, timeout_ms, resp, resp_max);
}

static void at_send(const char *cmd)
{
    usart3_flush();
    usart3_puts(cmd);
    usart3_puts("\r\n");
}

uint8_t esp_at(const char *cmd, const char *wait1, const char *wait2,
               uint16_t timeout_ms, char *resp, uint16_t resp_max)
{
    uint8_t rc;

    at_send(cmd);
    rc = wait_token(wait1, wait2, timeout_ms, resp, resp_max);

    if ((s_trace != 0u) && (rc != 1u))
    {
        /* 在 USART1 上镜像这次失败的交互。没有它，模块自己的应答
           （"DNS Fail" / "ERROR" / 静默）就完全看不见，从 GUI 上看
           所有失败都一模一样。                                          */
        usart1_puts("#AT-FAIL ");
        usart1_puts(cmd);
        usart1_puts(" => ");
        usart1_puts(((resp != 0) && (resp[0] != '\0')) ? resp : "(timeout)");
        usart1_puts("\r\n");
    }
    return rc;
}

uint8_t esp8266_probe(char *ver, uint16_t ver_max)
{
    char resp[ESP_LINE_MAX];
    uint8_t i;

    if (ver != 0 && ver_max > 0u) ver[0] = '\0';

    /* 上一次运行可能把模块留在透传模式（CIPMODE=1），或者它还在
       推送某个活跃 TCP 链路的 "+IPD"——这两种情况下普通的 "AT" 都会
       被吞掉。静默超过 1 s 后发 "+++" 是文档给出的退出办法；在健康的
       模块上它只会回 ERROR，随后的 flush 会把它清掉。                  */
    at_idle(100u);
    usart3_puts("+++");
    at_idle(1200u);
    usart3_flush();

    /* 模块可能还在启动（它先以 74880 波特率乱打一串信息），或者还
       忙着处理上一条残留命令：要重试，而不是第一次没等到就判定 E1。   */
    for (i = 0; i < 3u; i++)
    {
        if (esp_at("AT", "OK", 0, 1500u, resp, sizeof(resp)) == 1u)
        {
            s_module_ok = 1;

            if (esp_at("AT+GMR", "OK", "ERROR", 2000u, resp, sizeof(resp)) != 0u)
            {
                if (ver != 0 && ver_max > 1u)
                {
                    uint16_t n = 0;
                    while ((resp[n] != '\0') && (n < (uint16_t)(ver_max - 1u)))
                    {
                        ver[n] = resp[n];
                        n++;
                    }
                    ver[n] = '\0';
                }
            }
            return 1;
        }

        usart3_flush();
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    s_module_ok = 0;
    return 0;              /* 没插模块、波特率不对或跳线不对 */
}

/* 把字符串 s 追加到 *n 处的 cmd 末尾（带长度上限） */
static void cat(char *cmd, uint16_t *n, uint16_t max, const char *s)
{
    while ((*s != '\0') && (*n < max))
    {
        cmd[(*n)++] = *s++;
    }
}

static void cat_dec(char *cmd, uint16_t *n, uint16_t max, uint16_t v)
{
    char tmp[6];
    uint8_t k = 0;

    if (v == 0u)
    {
        if (*n < max) cmd[(*n)++] = '0';
        return;
    }
    while ((v > 0u) && (k < 5u))
    {
        tmp[k++] = (char)('0' + (v % 10u));
        v = (uint16_t)(v / 10u);
    }
    while (k > 0u)
    {
        if (*n < max) cmd[(*n)++] = tmp[--k];
    }
}

uint8_t esp8266_init(const char *ssid, const char *pass)
{
    char cmd[128];
    char resp[ESP_LINE_MAX];
    uint16_t n;

    s_link_up = 0;

    /* 关闭回显：解析会简单很多，接收流量也减半 */
    esp_at("ATE0", "OK", 0, 1000u, resp, sizeof(resp));
    if (esp_at("AT+CWMODE=1", "OK", "ERROR", 1000u, resp, sizeof(resp)) != 1u)
    {
        return 0;
    }

    /* 调低射频功率：默认的 20.5 dBm 突发会拉约 300 mA，可能把偏弱的
       3.3 V 电源拉垮——顺带也会把 DHT11 一起带下去。40 = 10 dBm，
       仍然能覆盖一个房间和一部手机热点。                                */
    esp_at("AT+RFPOWER=40", "OK", "ERROR", 1000u, resp, sizeof(resp));

    /* AT+CWJAP="ssid","pass" —— 普通路由器最多要 25 s */
    n = 0;
    cat(cmd, &n, sizeof(cmd) - 1u, "AT+CWJAP=\"");
    cat(cmd, &n, sizeof(cmd) - 1u, ssid);
    cat(cmd, &n, sizeof(cmd) - 1u, "\",\"");
    cat(cmd, &n, sizeof(cmd) - 1u, pass);
    cat(cmd, &n, sizeof(cmd) - 1u, "\"");
    cmd[n] = '\0';

    /* 成功 = 最后的 "OK"；密码错误 = "FAIL"/"ERROR" */
    if (esp_at(cmd, "OK", "FAIL", 25000u, resp, sizeof(resp)) != 1u)
    {
        return 0;
    }

    if (esp_at("AT+CIPMUX=0", "OK", "ERROR", 1000u, resp, sizeof(resp)) != 1u)
    {
        return 0;
    }

    return 1;
}

/* AT+CIPDOMAIN="host" -> "+CIPDOMAIN:1.2.3.4"
   成功时返回 1 并把点分四段 IP 写入 ip；ERROR/超时/0.0.0.0 返回 0。    */
uint8_t esp8266_resolve(const char *host, char *ip, uint16_t max)
{
    char cmd[96];
    char resp[ESP_LINE_MAX];
    uint16_t n = 0;
    uint16_t i = 0;
    uint16_t k = 0;
    uint8_t  digit = 0;

    if ((host == 0) || (ip == 0) || (max < 8u)) return 0;

    cat(cmd, &n, sizeof(cmd) - 1u, "AT+CIPDOMAIN=\"");
    cat(cmd, &n, sizeof(cmd) - 1u, host);
    cat(cmd, &n, sizeof(cmd) - 1u, "\"");
    cmd[n] = '\0';

    if (esp_at(cmd, "+CIPDOMAIN:", "ERROR", 8000u, resp, sizeof(resp)) != 1u)
    {
        return 0;
    }

    while ((resp[i] != '\0') && (resp[i] != ':')) i++;
    if (resp[i] != ':') return 0;
    i++;

    while ((resp[i] != '\0') && (k < (uint16_t)(max - 1u)))
    {
        ip[k++] = resp[i++];
    }
    ip[k] = '\0';

    if (k < 7u) return 0;                  /* 最短的合理形式：a.b.c.d */

    for (i = 0; i < k; i++)
    {
        if ((ip[i] != '.') && ((ip[i] < '0') || (ip[i] > '9'))) return 0;
        if ((ip[i] >= '1') && (ip[i] <= '9')) digit = 1;
    }
    return (uint8_t)((digit != 0u) ? 1u : 0u);
}

uint8_t esp8266_tcp_open(const char *host, uint16_t port)
{
    char cmd[96];
    char resp[ESP_LINE_MAX];
    uint16_t n = 0;
    uint8_t  rc;

    n = 0;
    cat(cmd, &n, sizeof(cmd) - 1u, "AT+CIPSTART=\"TCP\",\"");
    cat(cmd, &n, sizeof(cmd) - 1u, host);
    cat(cmd, &n, sizeof(cmd) - 1u, "\",");
    cat_dec(cmd, &n, sizeof(cmd) - 1u, port);
    cmd[n] = '\0';

    s_link_up = 0;
    rc = esp_at(cmd, "OK", "ERROR", 10000u, resp, sizeof(resp));
    if (rc == 0u) return 0;
    if (rc == 2u) return 0;

    s_link_up = 1;
    return 1;
}

uint8_t esp8266_tcp_send(const uint8_t *data, uint16_t len)
{
    char cmd[24];
    char resp[ESP_LINE_MAX];
    uint16_t n = 0;

    n = 0;
    cat(cmd, &n, sizeof(cmd) - 1u, "AT+CIPSEND=");
    cat_dec(cmd, &n, sizeof(cmd) - 1u, len);
    cmd[n] = '\0';

    at_send(cmd);

    /* 先等提示符 '>'（后面没有换行！），再发载荷，最后等 "SEND OK" */
    if (wait_token(">", "ERROR", 1000u, resp, sizeof(resp)) != 1u)
    {
        s_link_up = 0;
        return 0;
    }

    usart3_write((const char *)data, len);

    if (wait_token("SEND OK", "ERROR", 3000u, resp, sizeof(resp)) != 1u)
    {
        s_link_up = 0;
        return 0;
    }
    s_link_up = 1;
    return 1;
}

void esp8266_tcp_close(void)
{
    char resp[ESP_LINE_MAX];

    s_link_up = 0;
    esp_at("AT+CIPCLOSE", "OK", "ERROR", 1000u, resp, sizeof(resp));
}
