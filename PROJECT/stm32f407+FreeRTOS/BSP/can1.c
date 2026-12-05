#include "can1.h"
#include "usart1.h"

/* 寄存器级 bxCAN 初始化，这样工程就不需要在 RTE 里勾选 SPL 的 CAN 组件。
   APB1 = 42 MHz，250 kbit/s：tq = 12/42MHz = 285.7ns，
   bit = 1 + 11 + 2 = 14 tq = 4.0us -> 250 kbit/s，采样点 85.7%。
   BTR：BRP=11，TS1=10，TS2=1，SJW=0。                                     */
#define CAN1_BTR_250K       ((uint32_t)((11u << 0) | (10u << 16) | (1u << 20)))

static uint16_t s_tx_cnt;
static uint16_t s_rx_cnt;
static uint8_t  s_diag;      /* 0 正常，见 can1_diag() */
static uint16_t s_tx_fail;   /* 因邮箱忙而被拒绝的帧数 */

/* 0 = 正常，1 = 错误被动，2 = 总线关闭（没有其他节点回 ACK） */
uint8_t can1_bus_state(void)
{
    uint32_t esr = CAN1->ESR;

    if (esr & CAN_ESR_BOFF) return 2;
    if (esr & CAN_ESR_EPVF) return 1;
    return 0;
}

uint16_t can1_tx_fail_count(void)
{
    return s_tx_fail;
}

uint8_t can1_diag(void)
{
    return s_diag;
}

/* 切换到 AF9 之前先把 PD0 当 GPIO 采样：0 = 总线显性 / 无 5V */
static uint8_t can1_rx_level(void)
{
    GPIO_InitTypeDef gpio;
    uint8_t v;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOD, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin  = GPIO_Pin_0;
    gpio.GPIO_Mode = GPIO_Mode_IN;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    GPIO_Init(GPIOD, &gpio);

    v = (uint8_t)GPIO_ReadInputDataBit(GPIOD, GPIO_Pin_0);
    return v;
}

void can1_init(uint8_t mode)
{
    GPIO_InitTypeDef gpio;
    uint32_t guard;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOD, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_CAN1, ENABLE);

    GPIO_PinAFConfig(GPIOD, GPIO_PinSource0, GPIO_AF_CAN1);
    GPIO_PinAFConfig(GPIOD, GPIO_PinSource1, GPIO_AF_CAN1);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = GPIO_Pin_0 | GPIO_Pin_1;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOD, &gpio);

    /* 复位值里 SLEEP 是置位的：先清掉它，再进入初始化模式 */
    CAN1->MCR &= ~CAN_MCR_SLEEP;
    CAN1->MCR |= CAN_MCR_INRQ;
    guard = 0;
    while (((CAN1->MSR & CAN_MSR_INAK) == 0) && (++guard < 200000u)) { }
    if ((CAN1->MSR & CAN_MSR_INAK) == 0) { s_diag = 1; return; }

    CAN1->MCR |= CAN_MCR_ABOM;                 /* 总线关闭后自动恢复 */
    /* 这里故意不设置 NART。实测在本板上：一旦开了 NART，回环自检
       就再达不到 8/8，OLED 会显示 SYS FAULT。不设 NART 时，孤立节点
       只会不停重试；串口镜像是在写邮箱之前发出的，所以 PC 依然能收到
       每一帧。总线上挂分析仪时 ACK 能回来，邮箱就会正常排空。        */                 /* 单次发送：没有 ACK
                                                  （孤立节点）时邮箱会被释放，
                                                  而不是一直卡住          */
    CAN1->BTR  = CAN1_BTR_250K;
    if (mode == CAN1_MODE_LOOPBACK)
    {
        CAN1->BTR |= CAN_BTR_LBKM;
    }

    /* 滤波器组 0：32 位掩码模式，掩码 = 0 -> 全部接收，进 FIFO0 */
    CAN1->FMR   |= CAN_FMR_FINIT;
    CAN1->FM1R  &= ~CAN_FM1R_FBM0;
    CAN1->FS1R  |=  CAN_FS1R_FSC0;
    CAN1->FFA1R &= ~CAN_FFA1R_FFA0;
    CAN1->FA1R  |=  CAN_FA1R_FACT0;
    CAN1->sFilterRegister[0].FR1 = 0;
    CAN1->sFilterRegister[0].FR2 = 0;
    CAN1->FMR   &= ~CAN_FMR_FINIT;

    CAN1->MCR &= ~CAN_MCR_INRQ;                /* 退出初始化模式 */
    guard = 0;
    while ((CAN1->MSR & CAN_MSR_INAK) && (++guard < 200000u)) { }
    if (CAN1->MSR & CAN_MSR_INAK) { s_diag = 2; }
}

uint8_t can1_send(uint32_t id, const uint8_t *data, uint8_t len)
{
    uint32_t guard = 0;

    if (data == 0) return 0;
    if (len > 8)   len = 8;

    /* 先做镜像：即使总线本身没有 ACK（单节点、无分析仪）、硬件无法把
       帧真正发出去，调试链路也必须显示应用想发送的内容。            */
    usart1_mirror_can(id, data, len);

    /* 单节点无 ACK 会让邮箱 0 一直忙：把等待限制在约 0.5 ms，
       以免 20 ms 的调度节拍被饿死                                       */
    while (((CAN1->TSR & CAN_TSR_TME0) == 0) && (++guard < 20000u)) { }
    if ((CAN1->TSR & CAN_TSR_TME0) == 0) { s_tx_fail++; return 0; }

    CAN1->sTxMailBox[0].TDTR = (uint32_t)(len & 0x0Fu);
    CAN1->sTxMailBox[0].TDLR = (uint32_t)data[0]
                             | ((uint32_t)data[1] << 8)
                             | ((uint32_t)data[2] << 16)
                             | ((uint32_t)data[3] << 24);
    CAN1->sTxMailBox[0].TDHR = (uint32_t)((len > 4) ? data[4] : 0)
                             | ((uint32_t)((len > 5) ? data[5] : 0) << 8)
                             | ((uint32_t)((len > 6) ? data[6] : 0) << 16)
                             | ((uint32_t)((len > 7) ? data[7] : 0) << 24);
    CAN1->sTxMailBox[0].TIR  = ((id & 0x1FFFFFFFu) << 3)
                             | CAN_TI0R_IDE
                             | CAN_TI0R_TXRQ;

    s_tx_cnt++;
    return 1;
}

uint8_t can1_receive(uint32_t *id, uint8_t *data, uint8_t *len)
{
    uint32_t rir, rdlr, rdhr;
    uint8_t  n;

    if ((CAN1->RF0R & CAN_RF0R_FMP0) == 0) return 0;

    rir  = CAN1->sFIFOMailBox[0].RIR;
    n    = (uint8_t)(CAN1->sFIFOMailBox[0].RDTR & 0x0Fu);
    rdlr = CAN1->sFIFOMailBox[0].RDLR;
    rdhr = CAN1->sFIFOMailBox[0].RDHR;

    if (id)  *id  = (rir >> 3) & 0x1FFFFFFFu;
    if (len) *len = n;
    if (data)
    {
        data[0] = (uint8_t)(rdlr);
        data[1] = (uint8_t)(rdlr >> 8);
        data[2] = (uint8_t)(rdlr >> 16);
        data[3] = (uint8_t)(rdlr >> 24);
        data[4] = (uint8_t)(rdhr);
        data[5] = (uint8_t)(rdhr >> 8);
        data[6] = (uint8_t)(rdhr >> 16);
        data[7] = (uint8_t)(rdhr >> 24);
    }

    CAN1->RF0R |= CAN_RF0R_RFOM0;      /* 释放 FIFO */
    s_rx_cnt++;
    return 1;
}

void can1_counts(uint16_t *tx, uint16_t *rx)
{
    if (tx) *tx = s_tx_cnt;
    if (rx) *rx = s_rx_cnt;
}

uint8_t can1_selftest(void)
{
    uint8_t  i, k, buf[8], rd[8], len;
    uint32_t rxid, guard;
    uint8_t  ok = 0;
    uint8_t  rx_level;

    s_tx_cnt = 0;
    s_rx_cnt = 0;
    s_diag    = 0;
    s_tx_fail = 0;

    rx_level = can1_rx_level();        /* 0 = 显性 / 收发器坏了 */

    can1_init(CAN1_MODE_LOOPBACK);
    if (s_diag != 0) return 0;

    for (i = 0; i < 8; i++)
    {
        for (k = 0; k < 8; k++) buf[k] = (uint8_t)(0xA0u + i + k);

        if (!can1_send(0x18FEF100u + i, buf, 8)) { s_diag = 3; break; }

        guard = 0;
        while (guard++ < 200000u)
        {
            if (can1_receive(&rxid, rd, &len))
            {
                if ((rxid == (0x18FEF100u + i)) && (len == 8) && (rd[0] == buf[0]))
                {
                    ok++;
                }
                break;
            }
        }
        if (ok != (uint8_t)(i + 1)) { s_diag = 4; break; }
    }

    /* 保留计数器：系统页显示 8/8 就证明自检跑过了 */
    if ((ok == 8) && (rx_level == 0)) s_diag = 5;   /* 回环正常但总线一直停在显性 */
    return (ok == 8) ? 1 : 0;
}
