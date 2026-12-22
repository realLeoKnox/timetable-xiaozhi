/* Included by main.c and the host-side rendering tests. */
enum { HOME, DAY, WEEK, DETAIL, SETTINGS };
static bool from_week, auto_light=true, sensor_ok;
static int page, off, row, parent, option, level=5;
static bool asleep, online, syncing, failed, refresh;
static const char *wd[]={"日","一","二","三","四","五","六"};
static const char *items[]={"今日课表","单日课表","周课表","画面亮度","同步课表","WiFi 配网"};
static char notice[64];
#define AMBER RGB565(255,191,105)
#define SELECT RGB565(19,65,73)
#define RULE RGB565(45,59,79)
static int bound(int x,int limit){return x<0?0:x>limit?limit:x;}
static struct tm at(struct tm t,int delta){
    t.tm_mday+=delta;
    mktime(&t);
    return t;
}
static int monday(struct tm t){return -((t.tm_wday+6)%7);}
static int first_day(struct tm t,int d){return d+monday(at(t,d));}
static void say(const char *s){snprintf(notice,sizeof notice,"%s",s);}
static void go(int p,int d){
    if(p==DAY || p==HOME) from_week=false;
    page=p; off=bound(d+217,434)-217; row=0;
}
static void adjust(int step){
    auto_light=false;
    level=1+bound(level+step-1,4);
    snprintf(notice,sizeof notice,"画面亮度  %d%%",level*20);
}
static int minutes(const char *s){return atoi(s)*60+atoi(s+3);}
static const char *room(course_t *c,int w){
    for(int i=0;i<change_count;i++)
        if(changes[i].course==c-courses && changes[i].week==w) return changes[i].place;
    return c->location;
}
static course_t *upcoming(struct tm t,int *delta){
    course_t *a[MAX_COURSES];
    int w=teaching_week(&t);
    for(int d=0;d<217;d++){
        if(w && w+d/7>total_weeks) break;
        int n=courses_on(d,&t,a,MAX_COURSES);
        for(int i=0;i<n;i++) if(d || minutes(a[i]->start)>t.tm_hour*60+t.tm_min){
            *delta=d; return a[i];
        }
    }
    return NULL;
}
static void action(int k,bool held,struct tm t){
    static const int digits[]={0x16,0x19,0x0d,0x0c,0x18,0x5e,0x08,0x1c,0x5a};
    notice[0]=0;
    if(k==POWER){asleep=!asleep;return;}
    if(asleep){asleep=false;return;}
    if(k==ZERO || (held && (k==BACK || k==KEY_OK))){go(HOME,0);return;}
    if(k==PLUS || k==MINUS){adjust(k==PLUS?1:-1);return;}
    if(k==MENU){
        if(held) refresh=true;
        else if(page==SETTINGS) go(HOME,0);
        else {option=0;go(SETTINGS,0);}
        return;
    }
    if(k==BACK){
        if(page==DETAIL){page=parent;if(page==HOME) off=0;}
        else if(page==DAY && from_week) page=WEEK;
        else go(HOME,0);
        return;
    }
    for(int i=0;i<9;i++) if(k==digits[i]){
        parent=HOME;
        go(i<7?DAY:WEEK,monday(t)+(i<7?i:(i-7)*7));
        return;
    }
    int dir=(k==PREV || k==UP)?-1:1;
    if(page==SETTINGS){
        if(k==UP || k==DOWN) option=(option+dir+6)%6;
        if(option==3 && (k==NEXT || k==PREV)) adjust(dir);
        if(k==KEY_OK){
            if(option<3){parent=HOME;go(option,0);}
            else if(option==3){
                if(!sensor_ok) adjust(level==5?-4:1);
                else{
                    auto_light=!auto_light;
                    say(auto_light?"自动调光已开启":"手动亮度");
                }
            }
            else if(option==4) refresh=true;
        }
        return;
    }
    if(k==NEXT || k==PREV){
        int step=(held || page==WEEK)?7:1;
        parent=HOME;
        go(page==WEEK?WEEK:DAY,off+dir*step);return;
    }
    if(page==WEEK){
        if(k==KEY_OK){go(DAY,off);from_week=true;}
        else if(k==UP || k==DOWN) off=first_day(t,off)+(off-first_day(t,off)+dir+7)%7;
        return;
    }
    course_t *a[MAX_COURSES];
    int n=courses_on(off,&t,a,MAX_COURSES);
    if(k==UP || k==DOWN){
        if(page==HOME){go(DAY,0);parent=HOME;row=(k==UP && n)?n-1:0;}
        else if(n) row=(row+dir+n)%n;
    }
    if(k!=KEY_OK) return;
    if(page==DETAIL){page=parent;if(page==HOME) off=0;return;}
    if(page==HOME){
        int now=t.tm_hour*60+t.tm_min;
        for(int i=0;i<n;i++) if(minutes(a[i]->end)>now){
            row=i;parent=HOME;page=DETAIL;return;
        }
        int d=0;
        if(upcoming(t,&d)){go(DETAIL,d);parent=HOME;}
        else go(DAY,0);
    }else if(n){parent=DAY;page=DETAIL;}
}
static void label(int x,int y,const char *s,uint16_t color){draw_text(x,y,s,color,1);}
static void right(int x,int y,const char *s,uint16_t c){label(x-text_width(s,1),y,s,c);}
static void block(int x,int y,int width,int h,uint16_t c){
    fb_rect(x+3,y,width-6,h,c);fb_rect(x,y+3,width,h-6,c);
    fb_rect(x+1,y+1,width-2,h-2,c);
}
static void footer(const char *s){
    fb_rect(0,214,320,26,C_BG);fb_rect(12,214,296,1,RULE);
    label(12,220,notice[0]?notice:s,notice[0]?AMBER:C_DIM);
    const char *status=!online?"离线":syncing?"同步中":failed?"同步失败":last_fetch_str;
    right(308,220,status,failed||!online?AMBER:C_ACC);
}
static void heading(struct tm dt,const char *title){
    char b[64];int w=teaching_week(&dt);
    label(12,10,title,C_ACC);
    snprintf(b,sizeof b,"%02d/%02d  周%s",dt.tm_mon+1,dt.tm_mday,wd[dt.tm_wday]);
    right(308,10,b,C_TEXT);
    if(w>=1 && w<=total_weeks){snprintf(b,sizeof b,"第%d周",w);label(114,10,b,C_DIM);}
    fb_rect(12,34,296,1,RULE);
}
static void render(struct tm t){
    fb_fill(C_BG);
    if(page==HOME) off=0;
    struct tm dt=at(t,off);
    int w=teaching_week(&dt), now=t.tm_hour*60+t.tm_min;
    char b[128];
    course_t *a[MAX_COURSES];
    int n=courses_on(off,&t,a,MAX_COURSES);
    row=bound(row,n?n-1:0);
    if(page==DETAIL && !n) page=DAY;
    if(page==HOME){
        snprintf(b,sizeof b,"%02d:%02d:%02d",t.tm_hour,t.tm_min,t.tm_sec);
        draw_text(12,12,b,C_TEXT,2);
        snprintf(b,sizeof b,"%04d/%02d/%02d  周%s",t.tm_year+1900,t.tm_mon+1,t.tm_mday,wd[t.tm_wday]);
        right(308,8,b,C_DIM);
        if(w>0 && w<=total_weeks) snprintf(b,sizeof b,"第 %d 教学周",w);
        else strcpy(b,"学期外");
        right(308,30,b,C_ACC);
        int d=0, focus=0;
        while(focus<n && minutes(a[focus]->end)<=now) focus++;
        bool live=focus<n && minutes(a[focus]->start)<=now;
        course_t *c=live?a[focus]:upcoming(t,&d);
        block(10,55,300,87,C_CARD);
        fb_rect(10,65,3,66,live?AMBER:C_ACC);
        if(c){
            struct tm next=at(t,d);
            int left=d*1440+minutes(live?c->end:c->start)-now;
            if(live) snprintf(b,sizeof b,"上课中   %d分后下课",left);
            else if(d>1) snprintf(b,sizeof b,"下一节   %02d/%02d 周%s",next.tm_mon+1,next.tm_mday,wd[next.tm_wday]);
            else if(d) snprintf(b,sizeof b,"明天   %d小时%02d分后",left/60,left%60);
            else if(left>=60) snprintf(b,sizeof b,"下一节  %d小时%02d分后",left/60,left%60);
            else snprintf(b,sizeof b,"下一节   %d分钟后",left);
            label(22,63,b,live?AMBER:C_ACC);
            snprintf(b,sizeof b,"%s-%s",c->start,c->end);right(298,63,b,C_TEXT);
            draw_text_clip(22,89,c->name,C_TEXT,302);
            snprintf(b,sizeof b,"%s   %s",room(c,teaching_week(&next)),c->teacher);
            draw_text_clip(22,115,b,C_DIM,300);
            if(live){
                int start=minutes(c->start);
                fb_rect(22,137,270*(now-start)/(minutes(c->end)-start),2,AMBER);
            }
        }else label(22,90,"本学期暂无后续课程",C_TEXT);
        snprintf(b,sizeof b,"今天  %d 节",n);label(12,152,b,C_ACC);
        right(308,152,n?(focus==n?"已结束":"上下查看课程"):"今天无课",C_DIM);
        int base=bound(focus,n>2?n-2:0);
        if(!n){
            for(int i=0;i<7;i++){
                int day=monday(t)+i;
                int count=courses_on(day,&t,a,MAX_COURSES);
                int x=12+43*i;
                block(x,177,37,28,day?C_CARD:SELECT);
                label(x+3,183,wd[i==6?0:i+1],day?C_DIM:C_ACC);
                snprintf(b,sizeof b,"%d",count);label(x+21,183,b,C_TEXT);
            }
        }else for(int i=base;i<n && i<base+2;i++){
            int y=172+20*(i-base);
            label(12,y,a[i]->start,C_DIM);
            draw_text_clip(62,y,a[i]->name,minutes(a[i]->end)<=now?C_DIM:C_TEXT,230);
            draw_text_clip(238,y,room(a[i],w),C_DIM,310);
        }
        footer("左右换天   中键详情");
    }else if(page==DAY){
        heading(dt,off==0?"今天":off==1?"明天":"单日课表");
        if(!n) label(112,110,"当天无课程",C_DIM);
        int base=row/4*4;
        for(int i=base;i<n && i<base+4;i++){
            int y=40+(i-base)*43;
            course_t *c=a[i];
            if(i==row){block(9,y,302,41,SELECT);fb_rect(10,y+6,3,29,C_ACC);}
            label(20,y+3,c->start,C_ACC);label(20,y+21,c->end,C_DIM);
            draw_text_clip(76,y+3,c->name,C_TEXT,305);
            draw_text_clip(76,y+21,room(c,w),C_DIM,305);
        }
        snprintf(b,sizeof b,"%d/%d  上下选择  中键详情",n?row+1:0,n);footer(b);
    }else if(page==WEEK){
        heading(dt,"周课表");
        int first=first_day(t,off);
        for(int i=0;i<7;i++){
            int day=first+i,y=38+25*i;
            struct tm date=at(t,day);
            int count=courses_on(day,&t,a,MAX_COURSES);
            if(day==off) block(8,y,304,24,SELECT);
            snprintf(b,sizeof b,"周%s %02d/%02d",wd[date.tm_wday],date.tm_mon+1,date.tm_mday);
            label(15,y+4,b,day==off?C_ACC:C_TEXT);
            for(int j=0;j<count && j<7;j++) block(114+j*11,y+7,8,10,C_ACC);
            if(count) snprintf(b,sizeof b,"%d节  %s",count,a[0]->start);
            else strcpy(b,"无课");
            right(302,y+4,b,count?C_TEXT:C_DIM);
        }
        footer("左右换周   中键查看");
    }else if(page==DETAIL){
        heading(dt,"课程详情");
        course_t *c=a[row];
        snprintf(b,sizeof b,"%s - %s",c->start,c->end);
        draw_text(12,46,b,C_ACC,2);
        draw_text_clip(12,88,c->name,C_TEXT,312);
        label(12,115,"教师",C_DIM);draw_text_clip(62,115,c->teacher,C_TEXT,308);
        label(12,139,"教室",C_DIM);
        const char *s=room(c,w);
        int x=62,y=139;
        while(*s && y<=158){
            uint32_t cp;int len=utf8_next(s,&cp);char ch[5]={0};memcpy(ch,s,len);s+=len;
            if(x+text_width(ch,1)>308){x=62;y+=19;}
            if(y<=158) x=draw_text(x,y,ch,C_TEXT,1);
        }
        label(12,186,"周次",C_DIM);
        int weeks=bound(total_weeks,31),step=240/(weeks?weeks:1);
        for(int i=1;i<=weeks;i++){
            int px=62+(i-1)*step;
            fb_rect(px,188,step-2,12,(c->weeks_mask&(1u<<i))?C_ACC:RULE);
            if(i==w) fb_rect(px,202,step-2,2,AMBER);
        }
        footer("上下切换   中键返回");
    }else{
        heading(t,"功能菜单");
        for(int i=0;i<6;i++){
            int y=40+27*i;
            if(option==i) block(9,y,302,26,SELECT);
            label(20,y+5,items[i],option==i?C_ACC:C_TEXT);
            if(i==3){snprintf(b,sizeof b,"%s  %d%%",!sensor_ok?"手动":auto_light?"自动":"手动",level*20);right(299,y+5,b,C_DIM);}
            else right(299,y+5,i==4?(syncing?"同步中":"立即更新"):">",C_DIM);
        }

        right(282,180,online?"已连接":"未连接",C_ACC);
        footer("上下选择   中键确认");
    }
    if(level<5) for(int i=0;i<LCD_W*LCD_H;i++){
        unsigned p=fb[i];
        fb[i]=(((p>>11)*level/5)<<11)|((((p>>5)&63)*level/5)<<5)|((p&31)*level/5);
    }
}
