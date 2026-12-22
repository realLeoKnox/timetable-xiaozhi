#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef struct { uint8_t ssid[32], password[64]; } network_t;

static bool parse_network(const char *s,size_t len,network_t *out)
{
    if(len<10 || len>96 || memchr(s,0,len) || memchr(s,'\r',len)) return false;
    const char *sep=memchr(s,'\n',len);
    if(!sep) return false;
    size_t n=sep-s,p=len-n-1;
    if(n<1 || n>32 || p<8 || p>63 || memchr(sep+1,'\n',p)) return false;
    memset(out,0,sizeof(*out));
    memcpy(out->ssid,s,n);
    memcpy(out->password,sep+1,p);
    return true;
}
