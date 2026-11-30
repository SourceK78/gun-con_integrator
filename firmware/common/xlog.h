// どちらのコアからでも書けるログ。core0 が xlog_drain() で取り出して出力する。
// TinyUSB のホスト側ログ (CFG_TUSB_DEBUG_PRINTF) もここに流す。
#pragma once

#include <stddef.h>

void xlog_init(void);
int xlog_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// 溜まったログを最大 len-1 文字取り出す。取り出した文字数を返す
size_t xlog_drain(char *buf, size_t len);
