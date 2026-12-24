// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

using Emit = bool (*)(uint8_t, const uint8_t *, uint8_t, unsigned);

static bool number(const char *s, int low, int high, int &out, int base = 10) {
  if (!s || !*s) return false;
  char *end;
  long v = strtol(s, &end, base);
  if (*end || v < low || v > high) return false;
  out = (int)v;
  return true;
}

struct Scan {
  uint8_t selection, count, seed, type, seconds, fraction;
};

static bool scanReport(uint8_t id, const uint8_t *data, size_t size, Scan &scan) {
  if (!data) return false;
  if (size==7 && data[0]==4 && (id==0 || id==4)) {
    ++data; --size; id=4;
  }
  if (id!=4 || size!=6) return false;
  scan = {data[0],data[1],data[2],data[3],data[4],data[5]};
  return true;
}

static const char *command(char *s, Emit emit) {
  char *save=nullptr, *op=strtok_r(s," ",&save);
  if (!op) return "ERR command";
  char *a=strtok_r(nullptr," ",&save);
  char *b=strtok_r(nullptr," ",&save);
  if (strtok_r(nullptr," ",&save)) return "ERR args";
  int x=0, y=85;
  uint8_t data[4]={};
  int id=0, size=0;
  if (!strcmp(op,"q") && (!a || number(a,0,255,x)) && (!b || number(b,0,100,y))) {
    id=1; size=2; data[0]=x; data[1]=y*255/100;
  } else if (!strcmp(op,"b") && !b && number(a,0,31,x)) {
    id=2; size=4; data[x/8]=1u<<(x%8);
  } else if ((!strcmp(op,"p1") && !b) || (!strcmp(op,"p") && number(b,-127,127,y))) {
    if (!number(a,-127,127,x)) return "ERR axis";
    id=3; size=3; data[0]=uint8_t(x); data[1]=b ? uint8_t(y) : 128; data[2]=128;
  } else if (!strcmp(op,"i") && !b && number(a,0,255,x)) {
    id=4; size=1; data[0]=x;
  } else return "ERR command";
  return emit(id,data,size,id==2 ? 60 : 0) ? "OK" : "ERR USB";
}
