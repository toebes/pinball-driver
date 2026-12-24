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
#include "firmware_update.h"
static uint8_t port_types[6],game_reported_mask,node_address=1;
static bool hall_adc_ready,write_ok;
static unsigned conversions,fail_at;
static bool sample_hall_input(size_t port,uint16_t *sample){
    assert(port==conversions%6);
    *sample=640+port*16+(conversions/6>=16);
    return ++conversions!=fail_at;
}
static bool write_update_page(uint32_t page,const void *record,size_t size){
    assert(page==0x08005200 && size==28 && record);
    return write_ok;
}
static uint32_t last_game_sensor_report;
static uint8_t output[7];
static unsigned sends;
static void send_ring_frame(const uint8_t *frame,size_t count){assert(count==7);memcpy(output,frame,7);++sends;}
'''
tests=r'''
int main(void){
    for(unsigned value=0;value<256;value++){
        for(unsigned shift=0;shift<24;shift+=8){
            assert(half_brightness(value<<shift)==(((value+1)/2)<<shift));
        }
    }
    assert(half_brightness(0xffffff)==0x808080);
    assert(half_brightness(0x0180ff)==0x014080);
    puts("PASS: half brightness for all channel values and mixed colors");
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
    hall_baseline[1]=999;
    hall_change_pending[1]=true;
    assert(save_hall_settings()==RING_HALL_NOT_READY);
    hall_adc_ready=true;fail_at=100;
    assert(save_hall_settings()==RING_HALL_NOT_READY && hall_baseline[1]==999);
    conversions=fail_at=0;
    assert(save_hall_settings()==RING_HALL_WRITE_FAILED && hall_ball_present[1]);
    assert(hall_settings_sequence==0 && hall_baseline[1]==999);
    conversions=0;write_ok=true;
    assert(save_hall_settings()==RING_HALL_SAVED && conversions==192);
    for(unsigned i=0;i<6;i++){
        assert(hall_baseline_ready[i] && hall_baseline[i]==641+i*16);
        assert(!hall_ball_present[i] && !hall_change_pending[i]);
    }
    // Representative raw counts for the midpoints of the 13 displayed ranges.
    const unsigned empty[]={44,49,48,47,46,54,39,45,35,58,57,55,54};
    const unsigned half[]={0,1,1,1,1,0,1,0,1,1,1,1,1};
    const unsigned ball[]={42,47,46,45,44,52,37,42,33,56,55,54,52};
    for(unsigned i=0;i<13;i++){
        hall_baseline[0]=empty[i]*16+half[i]*8;
        track_hall_sample(0,ball[i]*16);assert(!hall_ball_present[0]);
        track_hall_sample(0,ball[i]*16);assert(hall_ball_present[0]);
        track_hall_sample(0,empty[i]*16);assert(hall_ball_present[0]);
        track_hall_sample(0,empty[i]*16);assert(!hall_ball_present[0]);
    }
    hall_baseline[0]=640;
    track_hall_sample(0,700);track_hall_sample(0,700);assert(!hall_ball_present[0]);
    track_hall_sample(0,616);track_hall_sample(0,617);
    track_hall_sample(0,616);assert(!hall_ball_present[0]);
    track_hall_sample(0,616);assert(hall_ball_present[0]);
    track_hall_sample(0,628);track_hall_sample(0,627);
    track_hall_sample(0,628);assert(hall_ball_present[0]);
    track_hall_sample(0,628);assert(!hall_ball_present[0]);
    puts("PASS: fresh calibration, failure recovery, two-sample thresholds, 13 representative drops");
}
'''
def section(a,b):
    first=source.index(a)
    return source[first:source.index(b,first)]
hall=section('enum {\n    HALL_PORT_COUNT','static const struct {')
hall+=section('static uint32_t half_brightness','static bool show_led_color')
hall+=section('static void track_hall_sample','static bool sample_hall_input')
hall+='#define HALL_SETTINGS_BASE 0x08005200U\n#define PORT_SETTINGS_BASE 0x08005100U\n'
hall+=section('/* Separate journal:', 'static bool hall_settings_valid')
hall+=section('static uint8_t save_hall_settings','static bool save_port_type')
file=work/'node-events.c';file.write_text(prefix+hall+source[start:end]+tests)
exe=work/'node-events.exe'
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-I',str(root/'shared/protocol'),str(file),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
assembly=(root/'firmware/py32/src/sk6812.S').read_text()
assert re.search(r'movs\s+r5,\s*#24',assembly)
assert re.search(r'str r1, \[r0\]\s*\.rept 6\s*nop\s*\.endr\s*str r4, \[r0\]\s*\.rept 10\s*nop\s*\.endr\s*str r2, \[r0\]',assembly)
assert 'subs r5, #1' in assembly and 'bne 1b' in assembly
print('PASS: 24-bit LED loop retains both original high-pulse instruction sequences (hardware timing still requires verification)')
