#include "iwdg.h"

/* LSI 约 32 kHz / 预分频 64 -> 每秒 500 个计数，
   所以重装载值 = timeout_ms / 2（2000 ms -> 1000 个计数）。          */
void iwdg_init(uint32_t timeout_ms)
{
    uint32_t rlr = timeout_ms / 2u;

    if (rlr < 2u)       rlr = 2u;
    if (rlr > 4095u)    rlr = 4095u;

    /* 调试器停住内核时冻结看门狗。没有这一条，开发期间每个断点都会
       变成一次莫名其妙的复位。量产版本仍会照常计数（反正那一位也
       只在接调试器时才起作用）。                                      */
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;

    IWDG->KR  = 0x5555u;           /* 解锁 PR / RLR                    */
    IWDG->PR  = 4u;                /* 计数时钟 = LSI / 64              */
    IWDG->RLR = rlr;
    IWDG->KR  = 0xCCCCu;           /* 开始计数（同时启动 LSI）         */
    IWDG->KR  = 0xAAAAu;           /* 第一次重装载                     */
}

void iwdg_reload(void)
{
    IWDG->KR = 0xAAAAu;
}
