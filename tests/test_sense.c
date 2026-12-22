#include <assert.h>
#include "sense.h"
int main(void){
    Button b={0};
    for(int i=1;i<=4;i++){
        unsigned t=i*3000;
        assert(!key_sample(&b,i,t));
        assert(!key_sample(&b,0,t+10));
        assert(!key_sample(&b,i,t+20));
        assert(!key_sample(&b,i,t+50));
        assert(!key_sample(&b,0,t+160));
        assert(key_sample(&b,0,t+200)==i);
        assert(!key_sample(&b,i,t+300));
        assert(!key_sample(&b,i,t+340));
        assert(key_sample(&b,i,t+1040)==i+4);
        assert(!key_sample(&b,i,t+1300));
        assert(!key_sample(&b,0,t+1450));
        assert(!key_sample(&b,0,t+1500));
    }
    Sense s={0};
    for(int i=0;i<20;i++) assert(!sense_update(&s,12,140,i*140));
    int normal=s.target;
    assert(!sense_update(&s,0,580,2800));
    assert(s.target==normal);
    assert(sense_update(&s,0,600,2940));
    for(int i=0;i<500;i++) assert(!sense_update(&s,0,600,3080+i*140));
    assert(s.target==1 && s.low && 73000-s.since_low>60000);
    for(int i=0;i<40;i++) assert(!sense_update(&s,800,137,74000+i*140));
    assert(s.target==5 && !s.low);
    assert(s.bright_samples==20);
    for(int i=0;i<500;i++) sense_update(&s,3,140,80000+i*140);
    assert(!s.low && s.bright_samples==0);
    assert(!sense_update(&s,800,-1,80000));
    assert(!sense_update(&s,800,700,80140));
    assert(!sense_update(&s,800,700,80280));
}
