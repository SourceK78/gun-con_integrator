#include "psx_guncon_proto.h"

psx_guncon_report_t psx_guncon_make_report(bool trigger, bool a, bool b, bool on_screen, float u, float v,
                                           const psx_guncon_range_t *range) {
    psx_guncon_report_t r;
    r.buttons = 0xFFFF;
    if (trigger)
        r.buttons &= (uint16_t)~PSX_GUNCON_BTN_TRIGGER;
    if (a)
        r.buttons &= (uint16_t)~PSX_GUNCON_BTN_A;
    if (b)
        r.buttons &= (uint16_t)~PSX_GUNCON_BTN_B;

    if (!on_screen || !(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f)) {
        r.x = PSX_GUNCON_NOLIGHT_X;
        r.y = PSX_GUNCON_NOLIGHT_Y;
    } else {
        r.x = (uint16_t)(range->x_min + u * (float)(range->x_max - range->x_min) + 0.5f);
        r.y = (uint16_t)(range->y_min + v * (float)(range->y_max - range->y_min) + 0.5f);
    }
    return r;
}

psx_guncon_report_t psx_justifier_make_report(bool trigger, bool start, bool back) {
    psx_guncon_report_t r = {.buttons = 0xFFFF, .justifier = true};
    if (trigger)
        r.buttons &= (uint16_t)~PSX_JUSTIFIER_BTN_TRIGGER;
    if (start)
        r.buttons &= (uint16_t)~PSX_JUSTIFIER_BTN_START;
    if (back)
        r.buttons &= (uint16_t)~PSX_JUSTIFIER_BTN_BACK;
    return r;
}

void psx_guncon_begin(psx_guncon_session_t *s) {
    s->index = 0;
    s->ignore = false;
    s->len = 0;
    s->cmd3 = 0;
}

bool psx_guncon_on_cmd(psx_guncon_session_t *s, uint8_t cmd, const psx_guncon_report_t *latest, uint8_t *next) {
    if (s->ignore)
        return false;
    if (s->index == 0) {
        if (cmd != 0x01) {  // 81h はメモリーカード宛て
            s->ignore = true;
            return false;
        }
        s->reply[1] = latest->justifier ? PSX_JUSTIFIER_ID_LO : PSX_GUNCON_ID_LO;
        s->reply[2] = latest->justifier ? PSX_JUSTIFIER_ID_HI : PSX_GUNCON_ID_HI;
        s->len = latest->justifier ? 5 : 9;
        s->reply[3] = (uint8_t)latest->buttons;
        s->reply[4] = (uint8_t)(latest->buttons >> 8);
        s->reply[5] = (uint8_t)latest->x;
        s->reply[6] = (uint8_t)(latest->x >> 8);
        s->reply[7] = (uint8_t)latest->y;
        s->reply[8] = (uint8_t)(latest->y >> 8);
    }
    // 2 バイト目のコマンド (通常 42h) は区別しない。本物の GunCon も設定モードを持たない。
    if (s->index == 3)
        s->cmd3 = cmd;
    s->index++;
    if (s->index >= s->len)
        return false;  // 最後のバイトの後は ACK を出さない
    *next = s->reply[s->index];
    return true;
}
