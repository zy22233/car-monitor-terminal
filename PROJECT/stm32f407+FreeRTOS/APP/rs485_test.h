#ifndef __RS485_TEST_H
#define __RS485_TEST_H

/* ===================================================================
 * RS485 收发通路最小测试（只为定位硬件故障，不参与正式功能）
 * ===================================================================
 *
 * 目的：把 Modbus、界面、传感器、CAN、上云全部绕开，只留
 *       USART1（调试串口 115200）+ USART2/RS485（19200 8N1）。
 *       两块板跑同一份代码，只靠下面的角色宏区分。
 *
 * 帧格式（固定 8 字节）：
 *   A5 5A <seq_lo> <seq_hi> 11 22 33 <sum>
 *   sum = 前 7 个字节之和（取低 8 位）
 *
 * 主机：每 300 ms 发一帧，等 100 ms 收应答，核对序号和校验和。
 * 从机：收到合法帧就原样回发（回发的帧主机能核对上）。
 *
 * 调试串口输出：
 *   主机  "M seq=N OK" / "M seq=N TIMEOUT" / "M seq=N BAD n=.."+十六进制
 *   从机  "S n=.."+十六进制 / "-> echo" / "-> 丢弃"
 *   两边  每 2 s 一行 "# tx=.. rx=.. ok=.. err=.. raw=.. pend=.."
 *
 * 怎么判读（这是重点）：
 *   raw 一直是 0        -> 这块板的 PA3 根本没接到收发器的 RO
 *                          （跳线插错、或者收发器/方向脚坏了）
 *   raw 在涨但全是乱码  -> 波特率或 A/B 接反
 *   主机 TIMEOUT，从机 raw 在涨 -> 主机发得出、从机收得到，
 *                          但从机发不出或主机收不到（看从机 tx 是否在涨）
 *
 * 测完务必把 RS485_TEST_MODE 改回 0，否则正式固件不会启动。
 */

/* 1 = main() 一进来就只跑这个测试，不启动任何别的任务
 * 0 = 正常固件                                                        */
#define RS485_TEST_MODE         0

/* 角色：1 = 主机，0 = 从机。两块板必须一主一从。
   2026-12-06 11:xx 蓝板发送侧故障已定性，改用两块黄板：黄#2 跑本工程当主站，
   黄#1 跑副板工程当从站。本工程恢复为主站（MASTER=1）。
   蓝板定位实验用的 RST_FORCE_DE / RST_FORCE_DI_LOW 已全部清 0。            */
#define RS485_TEST_ROLE_MASTER  1

/* 22:30 new experiment: force DI(PA2) low + DE(PG8) high, so the SP3485
   driver should hold the bus in the dominant state forever.
   Yellow board stays SLAVE and only listens.
     yellow fe/raw rising -> blue driver really reaches A/B (driver OK),
                             so the fault is that PA2 data never reaches DI
     yellow fe=0 raw=0    -> blue driver never drives: driver stage dead,
                             or DE not reaching pin 3, or DI pin wiring wrong
   Must be set back to 0 after this test.                                */
#define RST_FORCE_DI_LOW        0

/* 22:30 set to 1 again for the DI-low test (driver must stay enabled).  */
#define RST_FORCE_DE            0

/* 22:42 board capability probe: prints which peripherals really answer on
   this board (I2C scan / MPU6050 / DHT11 / ADC / W25Q128 / CAN / ESP8266).
   Set to 1 on the main project, flash it to the board you want to inspect.
   Sub project must stay 0 (it has no such drivers).                      */
#define RST_BOARD_PROBE         0
#define RS485_TEST_ROLE         RS485_TEST_ROLE_MASTER

/* 初始化 USART1 + RS485，建任务，起调度器。不返回。                   */
void rs485_test_run(void);

#endif
