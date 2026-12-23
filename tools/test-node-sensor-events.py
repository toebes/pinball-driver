"""Compile and test the node's actual bitmap reporting function on the host."""
from pathlib import Path
import re
import subprocess
root=Path(__file__).resolve().parents[1]
source=(root/'firmware/py32/src/main.c').read_text()
start=source.index('static void report_game_sensors(')
end=source.index('static uint8_t *append_color_value(',start)
work=root/'.local/node-event-tests'
work.mkdir(parents=True,exist_ok=True)
prefix=r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include "ring_frame.h"
enum {HALL_PORT_COUNT=6};
static uint8_t port_types[6],game_reported_mask,node_address=1;
static bool hall_baseline_ready[6],hall_ball_present[6];
static uint32_t last_game_sensor_report;
static uint8_t output[7];
static unsigned sends;
static void send_ring_frame(const uint8_t *frame,size_t count){assert(count==7);memcpy(output,frame,7);++sends;}
'''
tests=r'''
int main(void){
    port_types[0]=RING_PORT_LED_HALL;hall_baseline_ready[0]=true;hall_ball_present[0]=true;
    port_types[1]=RING_PORT_LED_HALL;hall_ball_present[1]=true;
    port_types[2]=RING_PORT_LED;hall_baseline_ready[2]=true;hall_ball_present[2]=true;
    report_game_sensors(1000);assert(sends==1 && output[0]==6 && output[1]==0x10 && output[2]==0x59);
    assert(output[3]==1 && output[4]==1);
    assert(ring_crc16(output,5)==((unsigned)output[5]<<8|output[6]));
    report_game_sensors(1001);assert(sends==1);
    hall_ball_present[0]=false;report_game_sensors(1005);assert(sends==2 && output[3]==0);
    report_game_sensors(1255);assert(sends==3);
    hall_baseline_ready[1]=true;report_game_sensors(1260);assert(sends==4 && output[3]==2 && output[4]==3);
    last_game_sensor_report=UINT32_MAX-100;report_game_sensors(25);assert(sends==4);
    report_game_sensors(151);assert(sends==5);
    puts("PASS: node mask/type/readiness, change reports, heartbeat, CRC and timer wrap");
}
'''
file=work/'node-events.c';file.write_text(prefix+source[start:end]+tests)
exe=work/'node-events.exe'
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-I',str(root/'shared/protocol'),str(file),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
assembly=(root/'firmware/py32/src/sk6812.S').read_text()
assert re.search(r'movs\s+r5,\s*#24',assembly)
assert re.search(r'str r1, \[r0\]\s*\.rept 6\s*nop\s*\.endr\s*str r4, \[r0\]\s*\.rept 10\s*nop\s*\.endr\s*str r2, \[r0\]',assembly)
assert 'subs r5, #1' in assembly and 'bne 1b' in assembly
print('PASS: 24-bit LED loop retains both original high-pulse instruction sequences (hardware timing still requires verification)')
