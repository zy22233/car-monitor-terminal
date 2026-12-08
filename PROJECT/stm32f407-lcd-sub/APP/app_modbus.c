#include "app_modbus.h"

/* ---------------- CRC ---------------- */

uint16_t modbus_crc16(const uint8_t *buf, uint16_t len)
{
    uint16_t crc = 0xFFFFu;
    uint16_t i;
    uint8_t  b;

    for (i = 0; i < len; i++)
    {
        crc ^= buf[i];
        for (b = 0; b < 8u; b++)
        {
            if ((crc & 1u) != 0u) crc = (uint16_t)((crc >> 1) ^ 0xA001u);
            else                 crc = (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

void modbus_append_crc(uint8_t *buf, uint16_t len)
{
    const uint16_t crc = modbus_crc16(buf, len);

    buf[len]      = (uint8_t)(crc & 0xFFu);      /* 线上低字节在前 */
    buf[len + 1u] = (uint8_t)(crc >> 8);
}

/* 帧尾的 CRC 对不对。短于 [地址 功能码 CRC2] 的帧一律算错 */
static uint8_t crc_ok(const uint8_t *f, uint16_t len)
{
    uint16_t crc;

    if (len < 4u) return 0u;
    crc = modbus_crc16(f, (uint16_t)(len - 2u));
    return ((f[len - 2u] == (uint8_t)(crc & 0xFFu)) &&
            (f[len - 1u] == (uint8_t)(crc >> 8))) ? 1u : 0u;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* [地址][功能码 | 0x80][异常码][CRC] */
static uint16_t exception(const uint8_t *req, uint8_t code,
                          uint8_t *resp, uint16_t resp_size)
{
    if (resp_size < 5u) return 0u;
    resp[0] = req[0];
    resp[1] = (uint8_t)(req[1] | 0x80u);
    resp[2] = code;
    modbus_append_crc(resp, 3u);
    return 5u;
}

/* ---------------- 请求处理 ---------------- */

uint16_t modbus_slave_handle(const uint8_t *req, uint16_t req_len,
                             uint16_t *regs, uint16_t reg_num,
                             uint8_t *resp, uint16_t resp_size)
{
    uint8_t  fc;
    uint16_t start;
    uint16_t qty;
    uint16_t n;
    uint16_t i;

    if ((req == 0) || (resp == 0) || (regs == 0)) return 0u;
    if ((req_len < 8u) || (req_len > MODBUS_REQ_MAX)) return 0u;
    if (crc_ok(req, req_len) == 0u) return 0u;
    if (req[0] != MB_SLAVE_ADDR) return 0u;

    fc    = req[1];
    start = rd16(&req[2]);

    switch (fc)
    {
    case MODBUS_FC_READ:
        if (req_len != 8u) return 0u;
        qty = rd16(&req[4]);
        if ((qty == 0u) || (qty > MODBUS_QTY_MAX))
        {
            return exception(req, MODBUS_EXC_VALUE, resp, resp_size);
        }
        if (((uint32_t)start + qty) > reg_num)
        {
            return exception(req, MODBUS_EXC_ADDR, resp, resp_size);
        }
        n = (uint16_t)(5u + 2u * qty);
        if (n > resp_size) return 0u;            /* 调用方缓冲区太小：只能沉默 */
        resp[0] = req[0];
        resp[1] = fc;
        resp[2] = (uint8_t)(2u * qty);
        for (i = 0; i < qty; i++)
        {
            resp[3u + 2u * i]      = (uint8_t)(regs[start + i] >> 8);
            resp[3u + 2u * i + 1u] = (uint8_t)(regs[start + i] & 0xFFu);
        }
        modbus_append_crc(resp, (uint16_t)(3u + 2u * qty));
        return n;

    case MODBUS_FC_WRITE_ONE:
        if (req_len != 8u) return 0u;
        if (start >= reg_num)
        {
            return exception(req, MODBUS_EXC_ADDR, resp, resp_size);
        }
        regs[start] = rd16(&req[4]);
        if (resp_size < 8u) return 0u;
        for (i = 0; i < 8u; i++) resp[i] = req[i];   /* 应答 = 原样回显 */
        return 8u;

    case MODBUS_FC_WRITE_MANY:
        if (req_len < 9u) return 0u;
        qty = rd16(&req[4]);
        if ((qty == 0u) || (qty > MODBUS_QTY_MAX) ||
            (req[6] != (uint8_t)(2u * qty)) ||
            (req_len != (uint16_t)(9u + 2u * qty)))
        {
            return exception(req, MODBUS_EXC_VALUE, resp, resp_size);
        }
        if (((uint32_t)start + qty) > reg_num)
        {
            return exception(req, MODBUS_EXC_ADDR, resp, resp_size);
        }
        for (i = 0; i < qty; i++)
        {
            regs[start + i] = rd16(&req[7u + 2u * i]);
        }
        if (resp_size < 8u) return 0u;
        resp[0] = req[0];
        resp[1] = fc;
        resp[2] = req[2];
        resp[3] = req[3];
        resp[4] = req[4];
        resp[5] = req[5];
        modbus_append_crc(resp, 6u);
        return 8u;

    default:
        return exception(req, MODBUS_EXC_FUNC, resp, resp_size);
    }
}

/* ============================ 主站侧 ============================ */

uint16_t modbus_build_read(uint8_t addr, uint16_t start, uint16_t qty,
                           uint8_t *out, uint16_t out_size)
{
    if ((out == 0) || (out_size < 8u)) return 0u;
    if ((qty == 0u) || (qty > MODBUS_QTY_MAX)) return 0u;

    out[0] = addr;
    out[1] = MODBUS_FC_READ;
    out[2] = (uint8_t)(start >> 8);
    out[3] = (uint8_t)(start & 0xFFu);
    out[4] = (uint8_t)(qty >> 8);
    out[5] = (uint8_t)(qty & 0xFFu);
    modbus_append_crc(out, 6u);
    return 8u;
}

uint16_t modbus_build_write_many(uint8_t addr, uint16_t start, uint16_t qty,
                                 const uint16_t *data,
                                 uint8_t *out, uint16_t out_size)
{
    uint16_t n;
    uint16_t i;

    if ((out == 0) || (data == 0)) return 0u;
    if ((qty == 0u) || (qty > MODBUS_QTY_MAX)) return 0u;

    n = (uint16_t)(9u + 2u * qty);
    if (out_size < n) return 0u;

    out[0] = addr;
    out[1] = MODBUS_FC_WRITE_MANY;
    out[2] = (uint8_t)(start >> 8);
    out[3] = (uint8_t)(start & 0xFFu);
    out[4] = (uint8_t)(qty >> 8);
    out[5] = (uint8_t)(qty & 0xFFu);
    out[6] = (uint8_t)(2u * qty);
    for (i = 0u; i < qty; i++)
    {
        out[7u + 2u * i]      = (uint8_t)(data[i] >> 8);
        out[7u + 2u * i + 1u] = (uint8_t)(data[i] & 0xFFu);
    }
    modbus_append_crc(out, (uint16_t)(n - 2u));
    return n;
}

uint8_t modbus_check_response(const uint8_t *req, uint16_t req_len,
                              const uint8_t *resp, uint16_t resp_len,
                              uint8_t *exc)
{
    uint16_t crc;
    uint16_t qty;
    uint16_t i;

    if (exc != 0) *exc = 0u;
    if ((req == 0) || (resp == 0) || (req_len < 8u) || (resp_len < 5u))
    {
        return MODBUS_RESP_BAD;
    }
    if (resp[0] != req[0]) return MODBUS_RESP_BAD;

    crc = modbus_crc16(resp, (uint16_t)(resp_len - 2u));
    if ((resp[resp_len - 2u] != (uint8_t)(crc & 0xFFu)) ||
        (resp[resp_len - 1u] != (uint8_t)(crc >> 8)))
    {
        return MODBUS_RESP_BAD;
    }

    /* 异常应答：[地址][功能码|0x80][异常码][CRC] */
    if (resp[1] == (uint8_t)(req[1] | 0x80u))
    {
        if (resp_len != 5u) return MODBUS_RESP_BAD;
        if (exc != 0) *exc = resp[2];
        return MODBUS_RESP_EXCEPTION;
    }
    if (resp[1] != req[1]) return MODBUS_RESP_BAD;

    if (req[1] == MODBUS_FC_READ)
    {
        qty = (uint16_t)(((uint16_t)req[4] << 8) | req[5]);
        if (resp[2] != (uint8_t)(2u * qty)) return MODBUS_RESP_BAD;
        if (resp_len != (uint16_t)(5u + 2u * qty)) return MODBUS_RESP_BAD;
        return MODBUS_RESP_OK;
    }

    if (req[1] == MODBUS_FC_WRITE_MANY)
    {
        if (resp_len != 8u) return MODBUS_RESP_BAD;
        for (i = 0u; i < 6u; i++)       /* 起始地址、数量必须原样回显 */
        {
            if (resp[i] != req[i]) return MODBUS_RESP_BAD;
        }
        return MODBUS_RESP_OK;
    }

    return MODBUS_RESP_BAD;
}

uint16_t modbus_parse_read(const uint8_t *resp, uint16_t resp_len,
                           uint16_t *regs, uint16_t max)
{
    uint16_t n;
    uint16_t i;

    if ((resp == 0) || (regs == 0) || (resp_len < 5u)) return 0u;
    if (resp[1] != MODBUS_FC_READ) return 0u;

    n = (uint16_t)(resp[2] / 2u);
    if (n > max) n = max;
    for (i = 0u; i < n; i++)
    {
        regs[i] = (uint16_t)(((uint16_t)resp[3u + 2u * i] << 8) |
                             (uint16_t)resp[4u + 2u * i]);
    }
    return n;
}
