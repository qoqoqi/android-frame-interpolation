// pwr <wait s> <seconds>: mean power of USB input + battery discharge, mW, and temperature of the battery
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static double r(const char *p) { FILE *f = fopen(p, "r"); double v = 0; if (f) { fscanf(f, "%lf", &v); fclose(f); } return v; }
#define P "/sys/class/power_supply/"
int main(int n, char **a) { usleep(atof(a[1]) * 1e6); double s = 0, q = 0; int k = atof(a[2]) * 20; for (int i = 0; i < k; i++) { double w = (r(P "usb/current_now") * r(P "usb/voltage_now") - r(P "battery/current_now") * r(P "battery/voltage_now")) / 1e9; s += w; q += w * w; usleep(50000); } s /= k; printf("%.0f mW", s); return 0; }
