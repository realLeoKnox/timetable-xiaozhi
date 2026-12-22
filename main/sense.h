#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int light, baseline, target, stable, falling, near, far;
    bool initialized, armed, low;
    uint32_t since_low;
    int bright_samples;
} Sense;

/* Raw ADC units. Reject brief shadows, require a clear-to-near transition. */
static inline bool sense_update(Sense *s, int als, int ps, uint32_t now){
    if(!s->initialized){
        s->initialized=true;
        s->light=als;
        s->baseline=ps<0?0:ps;
        s->target=5;
    }
    s->light=(s->light*3+als+2)/4;
    if(als<=1){
        if(!s->low){s->low=true;s->since_low=now;}
    }else if(als>=3) s->low=false;
    if(als>=6){
        if(s->bright_samples<20) s->bright_samples++;
    }else s->bright_samples=0;
    const int edge[]={0,6,32,125,370};
    int next=s->target;
    while(next<5 && s->light>edge[next]*6/5) next++;
    while(next>1 && s->light<edge[next-1]*4/5) next--;
    if(next!=s->falling){s->falling=next;s->stable=0;}
    if(next!=s->target && ++s->stable>=6) s->target=next;
    if(ps<0){s->near=0;s->far=0;s->armed=false;return false;}
    if(ps<s->baseline) s->baseline=ps;
    if(ps<=s->baseline+12){
        s->near=0;
        if(s->far<5) s->far++;
        if(s->far>=5) s->armed=true;
        s->baseline=(s->baseline*15+ps+8)/16;
    }else{
        s->far=0;
        if(ps>=s->baseline+36 && s->armed){
            if(++s->near>=2){s->armed=false;s->near=0;return true;}
        }else s->near=0;
    }
    return false;
}
typedef struct {int raw,down;uint32_t changed,start;bool held;} Button;
/* 1..4 short, 5..8 long. One event per complete press. */
static inline int key_sample(Button *s,int key,uint32_t now){
    if(s->raw!=key){s->raw=key;s->changed=now;return 0;}
    if(now-s->changed<25) return 0;
    if(key!=s->down){
        int previous=s->down;
        bool send=previous && !s->held && !key;
        s->down=key;s->start=now;s->held=false;
        if(send) return previous;
    }else if(key && !s->held && now-s->start>=700){
        s->held=true;return key+4;
    }
    return 0;
}
