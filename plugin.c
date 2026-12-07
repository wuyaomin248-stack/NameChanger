/* SPDX-License-Identifier: AGPL-3.0-only */
#include "lua_bridge.h"
#include "rename_script.h"
#include <math.h>
#include <stdlib.h>
#define OK(s) ((s).code==CABBIRD_STATUS_V1_OK)
typedef CabbirdGenerationHandleV1 Handle;
enum { IDLE,PENDING,SYNC,SUCCESS,REJECTED,CHANGED,UNAVAILABLE,TIMEOUT,STATES };
static const char *states[]={"idle","pending","sync","success","rejected","changed","unavailable","timeout"};
enum { TITLE,CURRENT,NEW_NAME,SUBMIT,REFRESH,INVALID,WORD_PENDING,WORD_SYNC,WORD_SUCCESS,WORD_REJECTED,WORD_CHANGED,WORD_UNAVAILABLE,WORD_TIMEOUT,WORDS };
static const char *keys[WORDS]={"window.title","field.current","field.name","action.submit","action.refresh","error.input","result.pending","result.sync","result.success","result.rejected","result.changed","result.unavailable","result.timeout"};
static const char *fallbacks[WORDS]={"Name Changer","Current name: {0}","New name","Submit rename","Refresh","Use 1-64 single-line characters; exclude control characters and < >","Rename submitted","Server accepted; checking the current name","Renamed to {0}","Server rejected the rename (code {0})","Account changed; enter the name again","Enter the game world, then refresh","No confirmed result after 30 seconds; refresh before continuing"};
typedef struct Model { int state,code;char name[257],identity[64],desired[257],error[1024]; } Model;
typedef struct Context {
    LuaBridge bridge;
    const CabbirdIl2CppServiceV1 *runtime;
    const CabbirdWindowServiceV1 *windows;
    const CabbirdLocalizationServiceV1 *locale;
    const CabbirdJsonServiceV1 *json;
    Handle window;SRWLOCK lock;volatile LONG started;
    Model model;int action;
    char draft[257],draft_identity[64],request_name[257],request_identity[64];
    char script[16384],reply[4096],words[WORDS][384];
    ULONGLONG next_poll,poll_until;
} Context;
static int busy(int state) { return state==PENDING||state==SYNC||state==TIMEOUT; }
static int valid_name(const char *s,size_t cap) {
    const char *end=memchr(s,0,cap);if(!end||end==s)return 0;
    wchar_t wide[257];WORD types[257];
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,(int)(end-s),wide,257);
    if(!n||!GetStringTypeW(CT_CTYPE1,wide,n,types))return 0;
    int count=0,nonspace=0;
    for(int i=0;i<n;i++) {
        unsigned v=(unsigned)wide[i];
        if(v<32||(v>=127&&v<=159)||v==0x2028||v==0x2029||v=='<'||v=='>')return 0;
        if(v<0xdc00||v>0xdfff)++count;
        nonspace|=!(types[i]&C1_SPACE);
    }
    return count<=64&&nonspace;
}
/* Decimal byte escapes preserve UTF-8 verbatim and prevent input becoming Lua code. */
static int literal(const char *s,char *out,size_t cap) {
    size_t n=strlen(s);if(cap<3||n>(cap-3)/4)return 0;
    out[0]='"';size_t at=1;
    for(size_t i=0;i<n;i++){snprintf(out+at,cap-at,"\\%03u",(unsigned char)s[i]);at+=4;}
    out[at++]='"';out[at]=0;return 1;
}
static void text(Context *c,int word,const char *arg,char *out,size_t cap) {
    size_t n=cap;CabbirdStringViewV1 a=sv(arg?arg:"");
    if(!OK(c->locale->translate(c->locale->user,sv(keys[word]),sv(fallbacks[word]),arg?&a:NULL,arg?1:0,out,&n)))
        snprintf(out,cap,"%s",fallbacks[word]);
}
static int get_string(Context *c,Handle doc,const char *key,char *out,size_t cap) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    size_t n=cap;memset(out,0,cap);
    int good=OK(c->json->string_value(c->json->user,h,out,&n))&&n>0&&n<=cap&&memchr(out,0,n)!=NULL;
    c->json->release(c->json->user,h);return good;
}
static int get_int(Context *c,Handle doc,const char *key,int *out) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    double v=0;int good=OK(c->json->number_value(c->json->user,h,&v))&&isfinite(v)&&v>=INT32_MIN&&v<=INT32_MAX&&floor(v)==v;
    if(good)*out=(int)v;
    c->json->release(c->json->user,h);return good;
}
static int parse(Context *c,Model *m) {
    Handle doc={0};if(!OK(c->json->parse(c->json->user,sv(c->reply),&doc)))return 0;
    char state[32];int schema=0;
    int good=get_int(c,doc,"schema",&schema)&&schema==1&&get_int(c,doc,"code",&m->code)&&
        get_string(c,doc,"state",state,sizeof(state))&&get_string(c,doc,"name",m->name,sizeof(m->name))&&
        get_string(c,doc,"identity",m->identity,sizeof(m->identity))&&get_string(c,doc,"desired",m->desired,sizeof(m->desired))&&
        get_string(c,doc,"error",m->error,sizeof(m->error));
    m->state=UNAVAILABLE;
    if(good){int found=0;for(int i=0;i<STATES-1;i++)if(!strcmp(state,states[i])){m->state=i;found=1;}good=found;}
    if(good&&m->state!=UNAVAILABLE)good=m->identity[0]&&m->name[0];
    if(good&&m->state==SUCCESS)good=m->code==0&&m->desired[0]&&!strcmp(m->name,m->desired);
    c->json->release(c->json->user,doc);return good;
}
static CabbirdStatusV1 CABBIRD_CALL evaluate(void *raw,const CabbirdIl2CppApiV1 *a) {
    Context *c=raw;int good=bridge_eval(&c->bridge,a,c->script,c->reply,sizeof(c->reply));
    return status(good?0:2,good?NULL:c->bridge.error);
}
static void CABBIRD_CALL update(void *raw,double dt) {
    (void)dt;Context *c=raw;if(!c->started)return;
    ULONGLONG now=GetTickCount64();int action;Model before;char name[257],identity[64];
    AcquireSRWLockExclusive(&c->lock);action=c->action;c->action=0;before=c->model;
    memcpy(name,c->request_name,sizeof(name));memcpy(identity,c->request_identity,sizeof(identity));ReleaseSRWLockExclusive(&c->lock);
    if(!action&&(!busy(before.state)||now<c->next_poll||!c->poll_until||now>=c->poll_until)) {
        if(busy(before.state)&&c->poll_until&&now>=c->poll_until){AcquireSRWLockExclusive(&c->lock);c->model.state=TIMEOUT;ReleaseSRWLockExclusive(&c->lock);}
        return;
    }
    char quoted_name[1031],quoted_id[263];Model result={0};result.state=UNAVAILABLE;
    if(!literal(name,quoted_name,sizeof(quoted_name))||!literal(identity,quoted_id,sizeof(quoted_id)))return;
    int n=snprintf(c->script,sizeof(c->script),"local operation='%s'\nlocal expected_identity=%s\nlocal desired_name=%s\n%s",action==2?"submit":"read",quoted_id,quoted_name,rename_script);
    if(action==2)c->poll_until=now+30000;
    c->bridge.error[0]=0;c->reply[0]=0;
    if(n<0||(size_t)n>=sizeof(c->script)||!OK(c->runtime->with_runtime(c->runtime->user,evaluate,c))||!parse(c,&result)) {
        memset(&result,0,sizeof(result));result.state=UNAVAILABLE;
        snprintf(result.error,sizeof(result.error),"%s",c->bridge.error[0]?c->bridge.error:"invalid rename response");
    }
    if(busy(result.state)) {
        if(!c->poll_until)c->poll_until=now+30000;
        if(now>=c->poll_until)result.state=TIMEOUT;
    }else if(result.state!=UNAVAILABLE)c->poll_until=0;
    c->next_poll=now+500;
    if(result.error[0]&&strcmp(result.error,before.error))c->bridge.core->log(c->bridge.core->user,2,sv(result.error));
    if(before.state!=result.state||action) {
        char line[192];snprintf(line,sizeof(line),"NameChanger result: state=%s code=%d current=%s",states[result.state],result.code,result.name[0]?"present":"unavailable");
        c->bridge.core->log(c->bridge.core->user,1,sv(line));
    }
    AcquireSRWLockExclusive(&c->lock);c->model=result;ReleaseSRWLockExclusive(&c->lock);
}
static void CABBIRD_CALL draw(void *raw,const CabbirdUiServiceV1 *ui) {
    Context *c=raw;if(!c->started)return;
    int32_t visible=0;if(!OK(c->windows->begin(c->windows->user,c->window,0,&visible)))return;
    if(visible) {
        Model m;int queued;
        if(!TryAcquireSRWLockShared(&c->lock)){c->windows->end(c->windows->user,c->window);return;}
        m=c->model;queued=c->action;ReleaseSRWLockShared(&c->lock);
        if(strcmp(c->draft_identity,m.identity)){snprintf(c->draft_identity,sizeof(c->draft_identity),"%s",m.identity);c->draft[0]=0;}
        char line[768];text(c,CURRENT,m.name[0]?m.name:"--",line,sizeof(line));ui->text_wrapped(ui->user,sv(line));
        ui->input_text(ui->user,sv(c->words[NEW_NAME]),c->draft,sizeof(c->draft),0);
        int valid=valid_name(c->draft,sizeof(c->draft));
        if(c->draft[0]&&!valid)ui->text_wrapped(ui->user,sv(c->words[INVALID]));
        int send=ui->button_enabled(ui->user,sv(c->words[SUBMIT]),0,0,!queued&&m.identity[0]&&!busy(m.state)&&valid&&strcmp(c->draft,m.name));
        ui->same_line(ui->user,0,10);
        int refresh=ui->button_enabled(ui->user,sv(c->words[REFRESH]),0,0,!queued);
        if(send||refresh){AcquireSRWLockExclusive(&c->lock);if(!c->action){c->action=send?2:1;if(send){memcpy(c->request_name,c->draft,sizeof(c->draft));memcpy(c->request_identity,m.identity,sizeof(m.identity));c->model.state=PENDING;}}ReleaseSRWLockExclusive(&c->lock);}
        int word=-1;const char *arg=NULL;char code[24];
        switch(m.state) {
        case PENDING:word=WORD_PENDING;break;
        case SYNC:word=WORD_SYNC;break;
        case SUCCESS:word=WORD_SUCCESS;arg=m.desired;break;
        case REJECTED:word=WORD_REJECTED;snprintf(code,sizeof(code),"%d",m.code);arg=code;break;
        case CHANGED:word=WORD_CHANGED;break;
        case UNAVAILABLE:word=WORD_UNAVAILABLE;break;
        case TIMEOUT:word=WORD_TIMEOUT;break;
        }
        if(word>=0){text(c,word,arg,line,sizeof(line));ui->text_wrapped(ui->user,sv(line));}
    }
    c->windows->end(c->windows->user,c->window);
}
static CabbirdStatusV1 CABBIRD_CALL load(const CabbirdHostApiV1 *h,void **out) {
    if(!h||h->struct_size<sizeof(*h)||h->api_major!=1||!h->query_service||!out)return status(1,"invalid host");
    *out=NULL;Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));if(!c)return status(5,"allocation failed");
    InitializeSRWLock(&c->lock);
    c->bridge.core=service(h,CABBIRD_CORE_SERVICE_V1_ID,sizeof(*c->bridge.core));
    c->runtime=service(h,CABBIRD_IL2CPP_SERVICE_V1_ID,sizeof(*c->runtime));
    c->windows=service(h,CABBIRD_WINDOW_SERVICE_V1_ID,sizeof(*c->windows));
    c->locale=service(h,CABBIRD_LOCALIZATION_SERVICE_V1_ID,sizeof(*c->locale));
    c->json=service(h,CABBIRD_JSON_SERVICE_V1_ID,sizeof(*c->json));
    const CabbirdUiServiceV1 *ui=service(h,CABBIRD_UI_SERVICE_V1_ID,sizeof(*ui));
    if(!c->bridge.core||!c->bridge.core->read_memory||!c->bridge.core->log||!c->runtime||!c->runtime->with_runtime||
        !c->windows||!c->windows->register_window||!c->windows->begin||!c->windows->end||
        !c->locale||!c->locale->translate||!c->json||!c->json->parse||!c->json->object_find||!c->json->string_value||!c->json->number_value||!c->json->release||
        !ui||!ui->text_wrapped||!ui->input_text||!ui->button_enabled||!ui->same_line){HeapFree(GetProcessHeap(),0,c);return status(2,"required public services unavailable");}
    for(int i=0;i<WORDS;i++)if(i!=CURRENT&&i!=WORD_SUCCESS&&i!=WORD_REJECTED)text(c,i,NULL,c->words[i],sizeof(c->words[i]));
    *out=c;return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL start(void *raw) {
    Context *c=raw;CabbirdWindowSpecV1 spec={0};spec.struct_size=sizeof(spec);spec.id=sv("name-changer");spec.title=sv(c->words[TITLE]);
    spec.initial_width=460;spec.initial_height=220;spec.minimum_width=330;spec.minimum_height=160;spec.maximum_width=8192;spec.maximum_height=8192;spec.default_open=1;
    CabbirdStatusV1 r=c->windows->register_window(c->windows->user,&spec,&c->window);if(!OK(r))return r;
    c->model.state=IDLE;c->action=1;InterlockedExchange(&c->started,1);
    c->bridge.core->log(c->bridge.core->user,1,sv("NameChanger 0.1.1 started: player-name requests are manual"));return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL stop(void *raw,uint32_t ms) {
    (void)ms;Context *c=raw;InterlockedExchange(&c->started,0);
    AcquireSRWLockExclusive(&c->lock);c->action=0;ReleaseSRWLockExclusive(&c->lock);
    /* Cabbird revokes scope-owned windows before on_stop; only forget the handle. */
    c->window.id=0;
    return status(0,NULL);
}
static void CABBIRD_CALL unload(void *raw) {if(raw)HeapFree(GetProcessHeap(),0,raw);}
CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1 *d) {
    if(!d||d->struct_size<sizeof(*d))return status(1,"invalid descriptor");
    *d=(CabbirdPluginDescriptorV1){sizeof(*d),1,0,sv("local.name-changer"),sv("Name Changer"),sv("Local"),sv("0.1.1"),load,start,stop,unload,update,draw};
    return status(0,NULL);
}
