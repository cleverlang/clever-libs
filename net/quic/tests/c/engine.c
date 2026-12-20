// The same harness runs natively and as a Wasm client of the actual dist module.
#include "clever_quic.h"
#ifndef __wasm__
#include <stdio.h>
#include <stdlib.h>
static void fail(int line) { fprintf(stderr, "engine.c:%d\n", line); exit(1); }
#else
extern void fail(int line);
#endif
typedef uint64_t U;
typedef uint8_t B;
static int checks;
#define CHECK(e) do { checks++; if (!(e)) fail(__LINE__); } while (0)
#define ERR(x) ((x) >= UINT64_MAX - 255)
#define OK(x) CHECK((x) == 0)
#define C(i) c[i], quic_conn_size()
#define Q(i) q[i], quic_qpack_size()
static U c[2][29000], keys[2][2496], q[2][1024], now = 1000000, result[8];
static B cid[2][8] = {{1,2,3,4,5,6,7,8}, {8,7,6,5,4,3,2,1}};
static B ws[4096], out[4096], wire[4096], msg[] = "abcdefghijklmnopqrstuvwxyz";
static B secret[2][32];
typedef struct { B b[1200]; U n; } Packet;
static Packet pkt[8];
static int equal(B *a, B *b, U n) {
    for (U j=0;j<n;j++) if (a[j]!=b[j]) return 0;
    return 1;
}

static void setup(U total, U window, U streams) {
    U lim[] = {total,window,window,window,streams,streams};
    U n = quic_tp_encode(wire,sizeof wire,lim);
    CHECK(n > 0 && n < 100);
    OK(quic_tp_decode(wire,n,result));
    for (int i=0;i<6;i++) CHECK(result[i]==lim[i]);
    CHECK(ERR(quic_tp_decode(wire,n-1,result)));
    CHECK(ERR(quic_tp_decode((B[]){4,1,8,4,1,5},6,result)));
    CHECK(ERR(quic_tp_decode((B[]){10,1,21},3,result)));
    CHECK(ERR(quic_tp_decode((B[]){4,2,1,2},4,result)));
    for (int i=0;i<2;i++) {
        OK(quic_conn_init(C(i),i,cid[i],8,cid[1-i],8,lim));
        OK(quic_conn_peer_params(C(i),wire,n));
        CHECK(ERR(quic_conn_peer_params(C(i),wire,n)));
    }
}

static void install(int s) {
    OK(quic_initial_secrets(secret[0],secret[1],cid[1],8));
    // Deterministic test traffic secrets in place of a TLS callback.
    for (int i=0;i<2;i++) secret[i][0] ^= s;
    for (int i=0;i<2;i++) {
        for (int rx=0;rx<2;rx++)
            OK(quic_conn_provide_secret(C(i),keys[i],s,rx,s==2?2:1,secret[i^rx]));
        if (s==2) OK(quic_conn_confirm(C(i)));
    }
}

static U sendpkt(int i, int s, int j) {
    U n = quic_conn_send(C(i),keys[i],ws,sizeof ws,s,pkt[j].b,1200,++now);
    CHECK(n<=1200 && (!n || s || n==1200));
    pkt[j].n=n;
    return n;
}
static void deliver(int i, int j) {
    CHECK(pkt[j].n>0);
    U n=quic_conn_recv(C(i),keys[i],ws,sizeof ws,pkt[j].b,pkt[j].n,now+=100000);
    CHECK(n==pkt[j].n);
}
static void pump(int s) {
    for (int j=0;j<200;j++) {
        int sent=0;
        for (int i=0;i<2;i++) if (sendpkt(i,s,7)) { deliver(1-i,7); sent++; }
        if (!sent) return;
    }
    CHECK(0);
}

static void exchange(void) {
    setup(8,6,2);
    B chosen[]={5,6,7,8};
    U limits[]={8,6,6,6,2,2};
    OK(quic_conn_init(C(1),1,chosen,4,cid[0],8,limits));
    OK(quic_conn_original_dcid(C(1),cid[1],8));
    U n=quic_tp_encode(wire,sizeof wire,limits);
    U end=quic_tp_append(wire,sizeof wire,n,15,cid[0],8);
    CHECK(end==n+10 && quic_tp_next(wire,end,n,result)==end);
    CHECK(result[0]==15 && result[2]==8 && equal(wire+result[1],cid[0],8));
    OK(quic_conn_peer_params(C(1),wire,end));
    for (int s=0;s<3;s++) {
        install(s);
        CHECK(quic_conn_feed_crypto(C(0),s,msg,9)==9);
        CHECK(quic_conn_feed_crypto(C(0),s,msg+9,6)==6);
        CHECK(sendpkt(0,s,0)>0);
        CHECK(sendpkt(0,s,1)>0);
        pkt[1].b[pkt[1].n-1]^=1;
        CHECK(ERR(quic_conn_recv(C(1),keys[1],ws,sizeof ws,pkt[1].b,pkt[1].n,++now)));
        pkt[1].b[pkt[1].n-1]^=1;
        deliver(1,1);
        OK(quic_conn_take_crypto(C(1),s,out,sizeof out));
        deliver(1,0);
        CHECK(quic_conn_take_crypto(C(1),s,out,sizeof out)==15 && equal(out,msg,15));
        CHECK(quic_conn_feed_crypto(C(1),s,msg,17)==17);
        pump(s);
        CHECK(quic_conn_take_crypto(C(0),s,out,sizeof out)==17 && equal(out,msg,17));
        if (s<2) for (int i=0;i<2;i++) OK(quic_conn_discard(C(i),keys[i],s));
    }
    for (int i=0;i<2;i++) {
        CHECK(quic_conn_open(C(i),0)==(U)i);
        CHECK(quic_conn_open(C(i),1)==(U)i+2);
        CHECK(quic_conn_write(C(i),i,msg,4,0)==4);
        CHECK(quic_conn_write(C(i),i,msg+4,5,1)==2); // stream blocked
        OK(quic_conn_write(C(i),i,msg,1,0));
        CHECK(quic_conn_write(C(i),i+2,msg+8,4,1)==2); // connection blocked
        OK(quic_conn_write(C(i),i+2,msg,1,0));
        CHECK(ERR(quic_conn_read(C(i),i+2,out,3,result)));
    }
    CHECK(sendpkt(0,2,0)>0 && sendpkt(0,2,1)>0);
    deliver(1,1);
    OK(quic_conn_stream_info(C(1),0,result));
    CHECK(result[7]==0);
    OK(quic_conn_read(C(1),0,out,6,result)); // gap
    deliver(1,0);
    pump(2);
    for (int i=0;i<2;i++) {
        CHECK(quic_conn_read(C(i),1-i,out,6,result)==6 && equal(out,msg,6) && !result[0]);
        CHECK(quic_conn_read(C(i),3-i,out,6,result)==2 && equal(out,msg+8,2));
        CHECK(ERR(quic_conn_write(C(i),3-i,msg,1,0)));
    }
    pump(2); // both MAX_STREAM_DATA and MAX_DATA
    for (int i=0;i<2;i++) {
        CHECK(quic_conn_write(C(i),i,msg+6,2,1)==2);
        CHECK(quic_conn_write(C(i),i+2,msg+10,2,1)==2);
        CHECK(quic_conn_write(C(i),1-i,msg+12,3,1)==3);
        CHECK(ERR(quic_conn_write(C(i),i,msg,1,0)));
    }
    pump(2);
    for (int i=0;i<2;i++) {
        CHECK(quic_conn_read(C(i),1-i,out,6,result)==2 && equal(out,msg+6,2) && result[0]==1);
        CHECK(quic_conn_read(C(i),3-i,out,6,result)==2 && equal(out,msg+10,2) && result[0]==1);
        CHECK(quic_conn_read(C(i),i,out,6,result)==3 && equal(out,msg+12,3) && result[0]==1);
    }
    pump(2);
    CHECK(quic_conn_open(C(0),0)==4 && quic_conn_open(C(0),0)==8);
    CHECK(ERR(quic_conn_open(C(0),0)));
    CHECK(quic_conn_open(C(0),1)==6 && quic_conn_open(C(0),1)==10);
    CHECK(ERR(quic_conn_open(C(0),1)));
    CHECK(quic_conn_write(C(0),4,msg,1,0)==1);
    pump(2);
    OK(quic_conn_stop(C(1),4,77));
    pump(2);
    CHECK(ERR(quic_conn_write(C(0),4,msg,1,0)));
    OK(quic_conn_stream_info(C(0),4,result));
    CHECK(result[4]==78 && result[5]==2);
    OK(quic_conn_read(C(1),4,out,6,result));
    CHECK(result[0]==2 && result[1]==77);
    OK(quic_conn_reset(C(0),6,42));
    pump(2);
    OK(quic_conn_read(C(1),6,out,6,result));
    CHECK(result[0]==2 && result[1]==42);
    OK(quic_conn_close(C(1),123));
    CHECK(sendpkt(1,2,0)>0);
    deliver(0,0);
    CHECK(quic_conn_status(C(0),result)==3 && result[0]==123);
    CHECK(quic_conn_status(C(1),result)==2);
    OK(sendpkt(0,2,0));
}

static void loss(void) {
    setup(8192,4096,1);
    install(2);
    OK(quic_conn_open(C(0),0));
    for (int j=0;j<5;j++) {
        CHECK(quic_conn_write(C(0),0,msg+j,1,0)==1);
        CHECK(sendpkt(0,2,j));
    }
    for (int j=4;j>=1;j--) deliver(1,j);
    OK(quic_conn_read(C(1),0,out,sizeof out,result));
    pump(2); // 0 lost by packet threshold
    CHECK(quic_conn_read(C(1),0,out,sizeof out,result)==5 && equal(out,msg,5));
    pump(2);
    CHECK(quic_conn_write(C(0),0,msg,4,0)==4);
    CHECK(sendpkt(0,2,0));
    U deadline=quic_conn_timer(C(0),now);
    CHECK(deadline>now);
    now=deadline;
    CHECK(quic_conn_timeout(C(0),now)==2);
    CHECK(sendpkt(0,2,1));
    deliver(1,1);
    deliver(1,0); // late original, same offset
    CHECK(quic_conn_read(C(1),0,out,sizeof out,result)==4 && equal(out,msg,4));
    pump(2);
    // Cross both receive and recovery ring boundaries.
    for (int j=0;j<200;j++) {
        CHECK(quic_conn_write(C(0),0,msg,26,0)==26);
        pump(2);
        CHECK(quic_conn_read(C(1),0,out,sizeof out,result)==26 && equal(out,msg,26));
        pump(2);
    }
    for (int j=0;j<40;j++) {
        U id=2+4*j;
        CHECK(quic_conn_open(C(0),1)==id);
        OK(quic_conn_write(C(0),id,msg,0,1));
        pump(2);
        OK(quic_conn_read(C(1),id,out,6,result));
        CHECK(result[0]==1);
        pump(2);
    }
}

static U instruct(int op,U v,B *name,U nl,B *value,U vl) {
    U n=quic_qpack_instruction(wire,sizeof wire,op,v,name,nl,value,vl);
    CHECK(n && n<=sizeof wire);
    if (op<=4) {
        for (int i=0;i<2;i++) CHECK(quic_qpack_encoder(Q(i),wire,n,ws,sizeof ws)==n);
    } else CHECK(quic_qpack_decoder(Q(1),wire,n)==n);
    return n;
}
#define INS(op,v) instruct(op,v,msg,0,msg,0)
static uint32_t decoded[32];
static U decode(B *b,U n) {
    return quic_qpack_dyn_decode(Q(0),b,n,out,sizeof out,decoded,32,1,result);
}
static void qpack(void) {
    for (int i=0;i<2;i++) OK(quic_qpack_init(Q(i),256,i,2));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){0},1,ws,sizeof ws)));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){63,226,1},3,ws,sizeof ws)));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){65,97,0},3,ws,sizeof ws)));
    INS(0,256);
    CHECK(decode((B[]){2,0,128},3)==UINT64_MAX-232); // blocked on first insert
    instruct(1,0,msg,3,msg+3,3);
    instruct(3,0,msg,0,msg+6,3);
    instruct(2,17,msg,0,msg+9,3);
    INS(4,2);
    B text[]="abcdefabcghiabcXYZ:methodGET";
    uint32_t fields[]={0,3,3,3, 6,3,9,3, 12,0x80000003,15,3, 18,7,25,3};
    U refs[]={0,1,3,UINT64_MAX};
    for (int k=0;k<3;k++) {
        U base=k==0?1:k==1?4:0;
        U n=quic_qpack_dyn_encode(Q(1),4,base,wire,sizeof wire,text,sizeof text-1,fields,16,refs,4);
        CHECK(n>2 && n<100);
        CHECK(wire[0]==5);
        if (!k) CHECK(wire[1]==130 && wire[2]==128 && wire[3]==16 && wire[4]==10);
        CHECK(decode(wire,n)==4 && result[2]==4 && result[0]==sizeof text-1);
        CHECK(equal(out,text,sizeof text-1) && decoded[9]==0x80000003);
        CHECK(ERR(quic_qpack_decode(wire,n,out,sizeof out,decoded,32,0,result)));
        CHECK(ERR(quic_qpack_encoder(Q(1),(B[]){32},1,ws,sizeof ws)));
        if (k==0) INS(7,4);
        INS(k==1?6:5,4);
    }
    CHECK(ERR(quic_qpack_decoder(Q(1),(B[]){132},1)));
    CHECK(ERR(quic_qpack_decoder(Q(1),(B[]){0},1)));
    CHECK(ERR(quic_qpack_decoder(Q(1),(B[]){1},1)));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){4},1,ws,sizeof ws)));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){128,5,1},3,ws,sizeof ws)));
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){255,127,0},3,ws,sizeof ws)));
    CHECK(ERR(decode((B[]){17,0,128},3))); // wire > full range
    CHECK(ERR(decode((B[]){5,132,16},3))); // negative base
    CHECK(ERR(decode((B[]){5,0,129},3))); // wrong required count
    CHECK(ERR(decode((B[]){5,0,16},3))); // post-base beyond required
    CHECK(ERR(decode((B[]){5,0,132},3))); // relative underflow
    CHECK(ERR(decode((B[]){255,255,255,255,255,255,255,255,255,255,127,0},12)));
    CHECK(decode((B[]){0,0,209},3)==1);
    INS(0,64);
    CHECK(ERR(decode((B[]){5,0,131,128},4))); // index 0 evicted
    CHECK(ERR(quic_qpack_dyn_encode(Q(1),4,1,wire,sizeof wire,text,sizeof text-1,fields,16,refs,4)));
    // Duplicate with self-eviction, byte and descriptor wrap, RIC wrap.
    for (U j=4;j<704;j++) {
        INS(4,0);
        U n=quic_qpack_dyn_encode(Q(1),0,j,wire,sizeof wire,text,sizeof text-1,fields,4,&j,1);
        CHECK(n==3 && wire[0]==1+(j+1)%16);
        CHECK(decode(wire,n)==1 && equal(out,text,6));
        INS(5,0);
    }
    INS(0,0);
    CHECK(ERR(quic_qpack_encoder(Q(0),(B[]){0},1,ws,sizeof ws)));
    CHECK(ERR(decode((B[]){1,0,128},3)));
}

// Build independently framed authenticated packets to exercise peer-side
// validation even for frames the local sender refuses to generate.
static U inject(B *body, U n, U pn) {
    B hdr[64];
    U h=quic_short_header(hdr,sizeof hdr,cid[1],8,0,0,pn,4);
    CHECK(h==13);
    U len=quic_protect(keys[0]+4*416,2,wire,sizeof wire,hdr,h,pn,body,n);
    CHECK(len==h+n+16);
    return quic_conn_recv(C(1),keys[1],ws,sizeof ws,wire,len,++now);
}
static void invalid(void) {
    B bad[][8]={
        {10,0,5,1,2,3,4,5}, // stream limit
        {10,4,1,1},         // stream count
        {10,3,1,1},         // server-only direction
        {10,1,1,1},         // locally initiated but unopened
        {17,2,9},           // credit on a receive-only stream
        {5,2,0},            // stop a receive-only stream
        {2,0,0,0,0},        // ACK of unsent packet
        {4,0,1,5}           // excessive reset final size
    };
    for (int i=0;i<8;i++) {
        setup(6,4,1);
        install(2);
        CHECK(ERR(inject(bad[i],8,0)));
        CHECK(quic_conn_status(C(1),result)==1);
    }
    setup(6,4,1);
    install(2);
    CHECK(!ERR(inject((B[]){14,0,3,1,42},5,0)));
    CHECK(!ERR(inject((B[]){14,0,2,2,41,42},6,1)));
    CHECK(ERR(inject((B[]){14,0,2,2,41,43},6,2))); // overlapping conflict
    setup(6,4,1);
    install(2);
    CHECK(!ERR(inject((B[]){15,0,3,1,42},5,0)));
    CHECK(ERR(inject((B[]){4,0,1,3},4,1))); // inconsistent final size
    setup(6,4,1);
    install(2);
    CHECK(!ERR(inject((B[]){14,0,3,1,42},5,0)));
    CHECK(ERR(inject((B[]){14,2,2,1,42},5,1))); // aggregate including gaps
    setup(6,4,1);
    install(2);
    CHECK(!ERR(inject((B[]){10,0,1,7},4,0)));
    CHECK(!ERR(inject((B[]){10,0,1,7},4,0))); // replay
    CHECK(quic_conn_read(C(1),0,out,4,result)==1 && out[0]==7);
    OK(quic_conn_read(C(1),0,out,4,result));
}

// Carry SETTINGS on a control stream, insertions on the encoder stream,
// HEADERS on a request stream and feedback on the decoder stream.
static void http3(void) {
    setup(8192,4096,4);
    install(2);
    U settings[]={1,128,7,1}, pairs[4], rec[8];
    CHECK(quic_conn_open(C(1),1)==3);
    wire[0]=0;
    U n=quic_h3_settings(wire,sizeof wire,1,settings,4,2);
    CHECK(n>1 && n<64 && quic_conn_write(C(1),3,wire,n,0)==n);
    pump(2);
    CHECK(quic_conn_read(C(0),3,out,sizeof out,result)==n && out[0]==0);
    CHECK(quic_h3_decode(out,n,1,2,rec,pairs,4)==n && rec[4]==2 && pairs[1]==128);
    for (int i=0;i<2;i++) OK(quic_qpack_init(Q(i),pairs[1],i,pairs[3]));
    CHECK(quic_conn_open(C(0),1)==2);
    wire[0]=2;
    U cap=quic_qpack_instruction(wire+1,100,0,128,msg,0,msg,0);
    CHECK(quic_qpack_encoder(Q(1),wire+1,cap,ws,sizeof ws)==cap);
    U add=quic_qpack_instruction(wire+1+cap,100,1,0,msg,3,msg+3,3);
    CHECK(quic_qpack_encoder(Q(1),wire+1+cap,add,ws,sizeof ws)==add);
    n=1+cap+add;
    CHECK(quic_conn_write(C(0),2,wire,n,0)==n);
    pump(2);
    CHECK(quic_conn_read(C(1),2,out,sizeof out,result)==n && out[0]==2);
    CHECK(quic_qpack_encoder(Q(0),out+1,n-1,ws,sizeof ws)==cap);
    CHECK(quic_qpack_encoder(Q(0),out+1+cap,add,ws,sizeof ws)==add);
    OK(quic_conn_open(C(0),0));
    B src[]=":methodGET:schemehttps:path/:authorityexample.orgabcdef";
    uint32_t f[]={0,7,7,3,10,7,17,5,22,5,27,1,28,10,38,11,49,3,52,3};
    U refs[]={UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,0};
    U len=quic_qpack_dyn_encode(Q(1),0,0,wire+2,100,src,sizeof src-1,f,20,refs,5);
    CHECK(len<64);
    CHECK(quic_h3_header(wire,2,0,1,len)==2);
    n=len+2;
    CHECK(quic_conn_write(C(0),0,wire,n,1)==n);
    pump(2);
    CHECK(quic_conn_read(C(1),0,wire,sizeof wire,result)==n && result[0]==1);
    CHECK(quic_h3_decode(wire,n,0,0,rec,pairs,4)==n && rec[0]==1);
    CHECK(decode(wire+rec[1],rec[2])==5 && equal(src,out,sizeof src-1));
    CHECK(quic_conn_open(C(1),1)==7);
    wire[0]=3;
    n=1+quic_qpack_instruction(wire+1,100,5,0,msg,0,msg,0);
    CHECK(quic_conn_write(C(1),7,wire,n,0)==n);
    pump(2);
    CHECK(quic_conn_read(C(0),7,out,sizeof out,result)==n && out[0]==3);
    CHECK(quic_qpack_decoder(Q(1),out+1,n-1)==1);
}

// One lost server packet followed by a full recovery ring of ACK-only
// packets. The missing frame must remain retransmittable.
static void pressure(void) {
    setup(4096,4096,2);
    install(2);
    pump(2);
    OK(quic_conn_open(C(0),0));
    CHECK(quic_conn_open(C(1),0)==1);
    CHECK(quic_conn_write(C(1),1,msg,10,1)==10);
    CHECK(sendpkt(1,2,0));
    for (int i=0;i<70;i++) {
        CHECK(quic_conn_write(C(0),0,msg,1,0)==1);
        CHECK(sendpkt(0,2,1));
        deliver(1,1);
        CHECK(sendpkt(1,2,2));
        deliver(0,2);
    }
    pump(2);
    OK(quic_conn_stream_info(C(0),1,result));
    CHECK(result[7]==10 && result[2]==11);
    CHECK(quic_conn_read(C(0),1,out,10,result)==10 && result[0]==1 && equal(msg,out,10));
}

// Independent wire examples from RFC 9204 Appendix B.2 through B.5.
static void appendix(void) {
    B enc[]="\x3f\xbd\x01\xc0\x0f" "www.example.com" "\xc1\x0c/sample/path";
    B text[]=":authoritywww.example.com:path/sample/path";
    B section[]={3,129,16,17};
    uint32_t f[]={0,10,10,15,25,5,30,12};
    U refs[]={0,1};
    for (int i=0;i<2;i++) {
        OK(quic_qpack_init(Q(i),220,i,1));
        U at=0;
        const U lengths[]={3,17,14};
        for (int j=0;j<3;j++) {
            for (U cut=0;cut<lengths[j];cut++)
                CHECK(ERR(quic_qpack_encoder(Q(i),enc+at,cut,ws,sizeof ws)));
            U n=quic_qpack_encoder(Q(i),enc+at,sizeof enc-1-at,ws,sizeof ws);
            CHECK(n==lengths[j]);
            at+=n;
        }
    }
    CHECK(quic_qpack_dyn_encode(Q(1),4,0,wire,64,text,sizeof text-1,f,8,refs,2)==4);
    CHECK(equal(wire,section,4) && decode(section,4)==2 && equal(out,text,sizeof text-1));
    CHECK(quic_qpack_decoder(Q(1),(B[]){132},1)==1);
    B insert[]="\x4a" "custom-key" "\x0c" "custom-value";
    for (int i=0;i<2;i++)
        CHECK(quic_qpack_encoder(Q(i),insert,sizeof insert-1,ws,sizeof ws)==24);
    CHECK(quic_qpack_decoder(Q(1),(B[]){1},1)==1);
    CHECK(quic_qpack_encoder(Q(1),(B[]){2},1,ws,sizeof ws)==1);
    B delayed[]={5,0,128,193,129};
    B request[]=":authoritywww.example.com:path/custom-keycustom-value";
    uint32_t list[]={0,10,10,15,25,5,30,1,31,10,41,12};
    U use[]={3,UINT64_MAX,2};
    CHECK(quic_qpack_dyn_encode(Q(1),8,4,wire,64,request,sizeof request-1,list,12,use,3)==5);
    CHECK(equal(wire,delayed,5));
    CHECK(decode(delayed,5)==UINT64_MAX-232);
    CHECK(quic_qpack_decoder(Q(1),(B[]){72},1)==1);
    CHECK(quic_qpack_encoder(Q(0),(B[]){2},1,ws,sizeof ws)==1);
    B replace[]="\x81\x0d" "custom-value2";
    for (int i=0;i<2;i++)
        CHECK(quic_qpack_encoder(Q(i),replace,sizeof replace-1,ws,sizeof ws)==15);
    CHECK(ERR(decode(section,4)));
    CHECK(decode((B[]){6,0,128},3)==1 && equal(out,(B*)"custom-keycustom-value2",23));
}

int run(void) {
    CHECK(quic_conn_size()==29000 && quic_qpack_size()==1024);
    exchange();
    loss();
    qpack();
    appendix();
    invalid();
    http3();
    pressure();
    return checks;
}
#ifndef __wasm__
int main(void) { printf("   native engine: %d checks\n",run()); }
#endif
