"""Host-test the actual journal functions from main.c, without programming hardware.

Run on Windows: python tools/test-hall-settings.py
Requires a native GCC on PATH. Builds only under ignored .local/.
"""
import os
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
source = (root / 'firmware/py32/src/main.c').read_text()
start = source.index('/* Separate journal:')
end = source.index('static bool save_port_type(', start)
functions = source[start:end]
tracking_start = source.index('static void track_hall_sample(')
tracking_end = source.index('static bool sample_hall_input(', tracking_start)
functions += source[tracking_start:tracking_end]
work = root / '.local/hall-settings-tests'
work.mkdir(parents=True, exist_ok=True)
includes = r'''
#include <windows.h>
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "ring_frame.h"
#include "firmware_update.h"
#include "update_flash.h"
enum { HALL_PORT_COUNT=6, HALL_BASELINE_SAMPLES=8, HALL_DETECT_COUNTS=32, HALL_RELEASE_COUNTS=16 };
static volatile uint16_t hall_baseline[6];
static volatile uint16_t hall_adc_raw[6];
static volatile bool hall_baseline_ready[6];
static volatile bool hall_ball_present[6];
static uint32_t hall_baseline_sum[6];
static uint8_t hall_sample_count[6];
static bool fail_write;
static bool write_update_page(uint32_t address, const void *data, size_t length)
{
    assert(address == HALL_SETTINGS_BASE || address == HALL_SETTINGS_BASE + 128U);
    memset((void *)(uintptr_t)address, 255, 128);
    memcpy((void *)(uintptr_t)address, data, fail_write ? 8 : length);
    return !fail_write;
}
'''
tests = r'''
static void reboot(void)
{
    memset((void *)hall_baseline, 0, sizeof hall_baseline);
    memset((void *)hall_baseline_ready, 0, sizeof hall_baseline_ready);
    hall_settings_sequence = 0;
    restore_hall_settings();
}
int main(void)
{
    void *flash = VirtualAlloc((void *)0x08000000, 65536,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(flash == (void *)0x08000000);
    memset(flash, 255, 65536);
    reboot();
    assert(!hall_baseline_ready[0]);
    assert(save_hall_settings() == RING_HALL_NOT_READY);
    for (size_t i=0; i<6; ++i) {
        hall_baseline[i] = 1800 + i;
        hall_baseline_ready[i] = true;
    }
    assert(save_hall_settings() == RING_HALL_SAVED);
    reboot();
    assert(hall_settings_sequence == 1);
    for (size_t i=0; i<6; ++i) {
        assert(hall_baseline[i] == 1800 + i && hall_baseline_ready[i]);
    }
    track_hall_sample(0, 1900); /* A ball is already present at startup. */
    assert(hall_baseline[0] == 1800 && hall_ball_present[0]);
    track_hall_sample(0, 1800);
    assert(!hall_ball_present[0]);
    hall_baseline[0] = 2200;
    fail_write = true;
    assert(save_hall_settings() == RING_HALL_WRITE_FAILED);
    reboot();
    assert(hall_baseline[0] == 1800 && hall_settings_sequence == 1);
    fail_write = false;
    hall_baseline[0] = 2300;
    assert(save_hall_settings() == RING_HALL_SAVED);
    reboot();
    assert(hall_baseline[0] == 2300 && hall_settings_sequence == 2);
    ((hall_settings_t *)(uintptr_t)(HALL_SETTINGS_BASE + 128))->crc ^= 1;
    reboot();
    assert(hall_baseline[0] == 1800 && hall_settings_sequence == 1);
    hall_settings_t *record = (hall_settings_t *)(uintptr_t)HALL_SETTINGS_BASE;
    record->sequence = UINT32_MAX;
    record->crc = firmware_crc32((const uint8_t *)record, offsetof(hall_settings_t, crc));
    memset((void *)(uintptr_t)(HALL_SETTINGS_BASE + 128), 255, 128);
    reboot();
    assert(hall_settings_sequence == UINT32_MAX);
    hall_baseline[0] = 2400;
    assert(save_hall_settings() == RING_HALL_SAVED);
    reboot();
    assert(hall_settings_sequence == 0 && hall_baseline[0] == 2400);
    puts("PASS: blank flash, readiness, all six baselines, reboot restore, ball present at boot, interrupted write, CRC fallback, sequence wrap");
    VirtualFree(flash, 0, MEM_RELEASE);
    return 0;
}
'''
harness = work / 'hall-settings-test.c'
harness.write_text(includes + functions + tests)
executable = work / 'hall-settings-test.exe'
subprocess.run([os.environ.get('CC', 'gcc'), '-std=c11', '-Wall', '-Wextra',
                '-Wno-int-to-pointer-cast', '-I', str(root / 'shared/protocol'),
                '-I', str(root / 'firmware/py32/src'), str(harness), '-o', str(executable)], check=True)
subprocess.run([str(executable)], check=True)
