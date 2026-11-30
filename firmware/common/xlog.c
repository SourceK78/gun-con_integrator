#include "xlog.h"

#include <stdarg.h>
#include <stdio.h>

#include "pico/critical_section.h"

#define XLOG_SIZE 2048

static char ring[XLOG_SIZE];
static size_t head, tail;  // head = 書き込み位置、tail = 読み出し位置
static critical_section_t lock;

void xlog_init(void) {
    critical_section_init(&lock);
}

int xlog_printf(const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0)
        return n;
    if (n >= (int)sizeof(buf))
        n = sizeof(buf) - 1;
    critical_section_enter_blocking(&lock);
    for (int i = 0; i < n; i++) {
        size_t next = (head + 1) % XLOG_SIZE;
        if (next == tail)
            break;  // 満杯なら捨てる
        ring[head] = buf[i];
        head = next;
    }
    critical_section_exit(&lock);
    return n;
}

size_t xlog_drain(char *buf, size_t len) {
    size_t n = 0;
    critical_section_enter_blocking(&lock);
    while (tail != head && n + 1 < len) {
        buf[n++] = ring[tail];
        tail = (tail + 1) % XLOG_SIZE;
    }
    critical_section_exit(&lock);
    buf[n] = 0;
    return n;
}
