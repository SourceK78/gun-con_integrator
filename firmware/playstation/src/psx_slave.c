#include "psx_slave.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "psx_slave.pio.h"

#define SM_CMD 0
#define SM_DAT 1  // ACK もこのステートマシンが出す

static PIO const pio = pio1;
static psx_slave_pins_t pins;
static uint pin_att;
static uint offset_cmd, offset_dat;
static bool att_before_clk;
static volatile bool irq10_enabled;  // 直近のポーリングでハイパーブラスターのパルスが許可されたか

static psx_guncon_session_t session;
static psx_guncon_report_t report = {0xFFFF, PSX_GUNCON_NOLIGHT_X, PSX_GUNCON_NOLIGHT_Y, false};
static volatile uint32_t polls;
// 診断用: ATT が上がった時点で何バイト受け取っていたかの分布と、直近のポーリングの中身
static volatile uint32_t len_hist[PSX_SLAVE_HIST_LEN];
static uint8_t cur_cmd[PSX_SLAVE_HIST_LEN], cur_len;
static uint8_t last_cmd[PSX_SLAVE_HIST_LEN], last_len;

void psx_slave_set_report(const psx_guncon_report_t *r) {
    // 読み手は同じコアの割り込みだけなので、割り込み禁止で十分
    uint32_t save = save_and_disable_interrupts();
    report = *r;
    restore_interrupts(save);
}

bool psx_slave_irq10_enabled(void) {
    return irq10_enabled;
}

uint32_t psx_slave_poll_count(void) {
    return polls;
}

void psx_slave_get_diag(psx_slave_diag_t *d) {
    uint32_t save = save_and_disable_interrupts();
    for (int i = 0; i < PSX_SLAVE_HIST_LEN; i++) {
        d->len_hist[i] = len_hist[i];
        d->last_cmd[i] = last_cmd[i];
    }
    d->last_len = last_len;
    d->last_reply = session;
    restore_interrupts(save);
}

static void cmd_irq(void);

static void restart_sm(uint sm, uint offset) {
    pio_sm_set_enabled(pio, sm, false);
    pio_sm_clear_fifos(pio, sm);
    pio_sm_restart(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_set(pio_pindirs, 0));
    pio_sm_exec(pio, sm, pio_encode_jmp(offset));
    pio_sm_set_enabled(pio, sm, true);
}

// ATT が上がった (ポーリング終了) ら途中のビット位置を捨てて待機に戻る
static void att_irq(uint gpio, uint32_t events) {
    if (gpio != pin_att || !(events & GPIO_IRQ_EDGE_RISE))
        return;
    // 残っている受信バイトを数えてから記録する
    cmd_irq();
    if (cur_len > 0) {
        len_hist[cur_len < PSX_SLAVE_HIST_LEN ? cur_len : PSX_SLAVE_HIST_LEN - 1]++;
        for (int i = 0; i < cur_len; i++)
            last_cmd[i] = cur_cmd[i];
        last_len = cur_len;
        cur_len = 0;
    }
    // 4 バイト目まで受け取った自分宛てのポーリングだけでパルスの許可を更新する
    if (!session.ignore && session.index >= 4)
        irq10_enabled = session.cmd3 & PSX_JUSTIFIER_IRQ_ENABLE;
    restart_sm(SM_CMD, offset_cmd);
    restart_sm(SM_DAT, offset_dat);
    psx_guncon_begin(&session);
}

static void __not_in_flash_func(cmd_irq)(void) {
    while (!pio_sm_is_rx_fifo_empty(pio, SM_CMD)) {
        uint8_t cmd = (uint8_t)(pio_sm_get(pio, SM_CMD) >> 24);
        uint8_t next;
        if (cur_len < PSX_SLAVE_HIST_LEN)
            cur_cmd[cur_len++] = cmd;
        bool first = session.index == 0;
        if (!psx_guncon_on_cmd(&session, cmd, &report, &next))
            continue;
        if (first)
            polls++;
        pio_sm_put(pio, SM_DAT, (uint8_t)~next);  // ACK を出してから DAT に出す (1 = Low に引く)
    }
}

static void init_open_drain(uint pin) {
    pio_gpio_init(pio, pin);
    gpio_pull_up(pin);  // 本体側にもプルアップがある。単体試験用
}

void psx_slave_init(const psx_slave_pins_t *p) {
    pins = *p;
    const bool legacy_order = pins.pin_clk == pins.pin_cmd + 1 && pins.pin_att == pins.pin_cmd + 2;
    att_before_clk = pins.pin_att == pins.pin_cmd + 1 && pins.pin_clk == pins.pin_cmd + 2;
    hard_assert(legacy_order || att_before_clk);
    psx_guncon_begin(&session);

    // 他のドライバ (ws2812) が空きを探すときに重ならないよう確保しておく
    pio_claim_sm_mask(pio, (1u << SM_CMD) | (1u << SM_DAT));

    if (att_before_clk) {
        offset_cmd = pio_add_program(pio, &psx_cmd_att_clk_program);
        offset_dat = pio_add_program(pio, &psx_dat_att_clk_program);
    } else {
        offset_cmd = pio_add_program(pio, &psx_cmd_program);
        offset_dat = pio_add_program(pio, &psx_dat_program);
    }

    // 入力: CMD, CLK, ATT (PIO は機能選択に関係なく入力を読める)
    pin_att = pins.pin_att;
    const uint input_pins[] = {pins.pin_cmd, pins.pin_clk, pins.pin_att};
    for (uint i = 0; i < 3; i++) {
        gpio_init(input_pins[i]);
        gpio_set_dir(input_pins[i], GPIO_IN);
        gpio_pull_up(input_pins[i]);
    }

    // 出力: DAT, ACK (値 0 固定、方向で Low / Hi-Z を切り替える)
    // DAT は out/set、ACK は side-set で独立して方向を操作する。
    init_open_drain(pins.pin_dat);
    init_open_drain(pins.pin_ack);
    const uint32_t mask = (1u << pins.pin_dat) | (1u << pins.pin_ack);
    pio_sm_set_pins_with_mask(pio, SM_DAT, 0, mask);
    pio_sm_set_pindirs_with_mask(pio, SM_DAT, 0, mask);

    pio_sm_config c = att_before_clk ? psx_cmd_att_clk_program_get_default_config(offset_cmd)
                                      : psx_cmd_program_get_default_config(offset_cmd);
    sm_config_set_in_pins(&c, pins.pin_cmd);
    sm_config_set_in_shift(&c, true, true, 8);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    pio_sm_init(pio, SM_CMD, offset_cmd, &c);

    c = att_before_clk ? psx_dat_att_clk_program_get_default_config(offset_dat)
                       : psx_dat_program_get_default_config(offset_dat);
    sm_config_set_in_pins(&c, pins.pin_cmd);
    sm_config_set_out_pins(&c, pins.pin_dat, 1);
    sm_config_set_set_pins(&c, pins.pin_dat, 1);
    sm_config_set_sideset_pins(&c, pins.pin_ack);
    sm_config_set_out_shift(&c, true, false, 8);
    // ACK の待ち時間を 120MHz で数えているので、クロックが違えば合わせて分周する
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / 120e6f);
    pio_sm_init(pio, SM_DAT, offset_dat, &c);

    pio_set_irq0_source_enabled(pio, pis_sm0_rx_fifo_not_empty, true);
    irq_set_exclusive_handler(PIO1_IRQ_0, cmd_irq);
    irq_set_priority(PIO1_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);
    irq_set_enabled(PIO1_IRQ_0, true);

    // ATT の処理と CMD の処理が互いに割り込まないよう同じ優先度にする
    gpio_set_irq_enabled_with_callback(pin_att, GPIO_IRQ_EDGE_RISE, true, att_irq);
    irq_set_priority(IO_IRQ_BANK0, PICO_HIGHEST_IRQ_PRIORITY);

    pio_enable_sm_mask_in_sync(pio, (1u << SM_CMD) | (1u << SM_DAT));
}
