/*
 * rr3.h -- glue between java.c (fake Java side) and main.c (loader loop).
 */
#ifndef RR3_H
#define RR3_H

void rr3_queue_event(int type, int a, int b, int c, int d);
void rr3_run_on_ui_thread(long long ptr);
void rr3_swap(void);

void rr3_audio_create(int rate, int channels, int bits, int size);
void rr3_audio_start(void);
void rr3_audio_stop(void);

#endif
