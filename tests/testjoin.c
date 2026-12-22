#include "credentials.h"
#include <assert.h>
#define TEST(V) parse_network(V,sizeof(V)-1,&t)
int main(void){
 network_t t;
 assert(TEST("网络 &+%\n 12&#+34 "));
 assert(!strcmp((char*)t.ssid,"网络 &+%"));
 assert(!strcmp((char*)t.password," 12&#+34 "));
 assert(!TEST("x\n1234567"));
 assert(!TEST("x\nabcdefgh\n"));
 assert(!TEST("\nabcdefgh9"));
 assert(!TEST("x\nabcdefgh\0"));
 assert(!TEST("x\r\nabcdefgh"));
 assert(!TEST("abcdefghijabcdefghijabcdefghij123\nabcdefgh"));
 assert(TEST("abcdefghijabcdefghijabcdefghij12\nabcdefgh"));
 assert(TEST("x\nabcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij123"));
 assert(!TEST("x\nabcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij1234"));
}
