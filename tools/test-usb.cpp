// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include "../firmware/ios_usb_hid_bci/protocol.h"

struct Event { uint8_t id, data[8], n; unsigned hold; };
static Event events[8];
static int used;
static bool accept=true;
static bool capture(uint8_t id, const uint8_t *data, uint8_t n, unsigned hold) {
  assert(used<8 && n<=8);
  auto &e=events[used++];
  e.id=id; e.n=n; e.hold=hold; memcpy(e.data,data,n);
  return accept;
}
static void check(const char *text,int count) {
  used=0;
  char line[256]; strcpy(line,text);
  const char *result=command(line,capture);
  assert((!strcmp(result,"OK"))==(count>0) && used==count);
}
int main() {
  check("q 7 100",1); assert(events[0].id==1 && events[0].data[1]==255);
  check("q",1); assert(events[0].data[1]==216);
  check("b 31",1); assert(events[0].id==2 && events[0].n==4 && events[0].data[3]==128 && events[0].hold==60);
  check("p -127 127",1); assert(events[0].id==3 && !memcmp(events[0].data,"\x81\x7f\x80",3));
  check("p1 0",1); assert(events[0].data[1]==128);
  check("i 255",1); assert(events[0].id==4 && events[0].data[0]==255 && events[0].hold==0);
  check("q 1 101",0); check("b 32",0); check("p -128 1",0);
  check("i -1",0); check("p1 1 2",0); check("i 4x",0);
  Scan ev; uint8_t bytes[]={4,7,11,3,5,1,128};
  assert(scanReport(4,bytes+1,6,ev) && ev.selection==7 && ev.count==11 && ev.seed==3);
  assert(scanReport(0,bytes,7,ev) && ev.type==5 && ev.seconds==1 && ev.fraction==128);
  assert(scanReport(4,bytes,7,ev));
  assert(!scanReport(4,bytes,5,ev) && !scanReport(3,bytes,7,ev));
  char failure[]="b 3";
  used=0; accept=false;
  assert(!strcmp(command(failure,capture),"ERR USB") && used==1);
  puts("bci USB command tests OK");
}
