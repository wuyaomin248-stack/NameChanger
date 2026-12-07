/* Exercise production input, render-to-Game intents, deadlines and public entry. */
#include "../plugin.c"
#include <assert.h>
static unsigned runtime_calls,releases,draws;
static int want_submit,want_refresh,last_submit_enabled;
static const char *input_value="New";
static CabbirdStatusV1 CABBIRD_CALL runtime_(void *u,CabbirdIl2CppCallbackV1 fn,void *data) {
    (void)u;(void)fn;(void)data;++runtime_calls;return status(2,"fixture runtime unavailable");
}
static void CABBIRD_CALL log_(void *u,uint32_t level,CabbirdStringViewV1 s){(void)u;(void)level;(void)s;}
static CabbirdStatusV1 CABBIRD_CALL begin_(void *u,Handle h,uint32_t flags,int32_t *visible){(void)u;(void)h;(void)flags;*visible=1;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL end_(void *u,Handle h){(void)u;(void)h;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL release_(void *u,Handle h){(void)u;assert(h.id);++releases;return status(releases>1?3:0,NULL);}
static void CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s){(void)u;assert(s.data&&s.size);++draws;}
static int CABBIRD_CALL input_(void *u,CabbirdStringViewV1 label,char *s,size_t cap,uint32_t flags) {
    (void)u;(void)label;(void)flags;snprintf(s,cap,"%s",input_value);return 1;
}
static int CABBIRD_CALL button_(void *u,CabbirdStringViewV1 s,float w,float h,int enabled) {
    (void)u;(void)w;(void)h;
    if(s.size==strlen("Submit rename")&&!strncmp(s.data,"Submit rename",s.size)){last_submit_enabled=enabled;return want_submit&&enabled;}
    return want_refresh&&enabled;
}
static void CABBIRD_CALL same_line_(void *u,float x,float space){(void)u;(void)x;(void)space;}
static CabbirdStatusV1 CABBIRD_CALL translate_(void *u,CabbirdStringViewV1 key,CabbirdStringViewV1 fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t *cap) {
    (void)u;(void)key;(void)args;(void)count;
    if(*cap<=fallback.size)return status(4,"buffer too small");
    memcpy(out,fallback.data,fallback.size);out[fallback.size]=0;*cap=fallback.size+1;return status(0,NULL);
}
int main(void) {
    assert(valid_name("Stars",6)&&valid_name("\xe6\x98\x9f\xe5\x8e\x9f\xf0\x9f\x8d\x80",11));
    assert(!valid_name("",1)&&!valid_name("  ",3)&&!valid_name("\xe3\x80\x80",4));
    assert(!valid_name("x\ny",4)&&!valid_name("x\x7f",3)&&!valid_name("<name>",7));
    assert(!valid_name("\xc0\xaf",3)&&!valid_name("\xed\xa0\x80",4));
    char bound[66];memset(bound,'A',sizeof(bound));bound[64]=0;assert(valid_name(bound,sizeof(bound)));
    bound[64]='A';bound[65]=0;assert(!valid_name(bound,sizeof(bound)));
    char out[64];assert(literal("A\"\\\n",out,sizeof(out))&&!strcmp(out,"\"\\065\\034\\092\\010\""));
    assert(!literal("A",out,2)&&!literal("AA",out,10)&&literal("AA",out,11));
    puts("PASS native input: UTF-8, Unicode whitespace, controls, 64-character bound and Lua byte escaping");
    Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));assert(c);InitializeSRWLock(&c->lock);
    CabbirdCoreServiceV1 core={0};core.log=log_;c->bridge.core=&core;
    CabbirdIl2CppServiceV1 runtime={0};runtime.with_runtime=runtime_;c->runtime=&runtime;
    CabbirdWindowServiceV1 windows={0};windows.begin=begin_;windows.end=end_;windows.release_window=release_;c->windows=&windows;
    CabbirdLocalizationServiceV1 locale={0};locale.translate=translate_;c->locale=&locale;
    CabbirdUiServiceV1 ui={0};ui.text_wrapped=text_;ui.input_text=input_;ui.button_enabled=button_;ui.same_line=same_line_;
    for(int i=0;i<WORDS;i++)snprintf(c->words[i],sizeof(c->words[i]),"%s",fallbacks[i]);
    c->started=1;c->window.id=1;strcpy(c->model.name,"Old");strcpy(c->model.identity,"7:42");
    update(c,0);assert(runtime_calls==0);
    want_submit=1;draw(c,&ui);assert(c->action==2&&c->model.state==PENDING&&last_submit_enabled);
    assert(!strcmp(c->request_name,"New")&&!strcmp(c->request_identity,"7:42")&&runtime_calls==0);
    draw(c,&ui);assert(c->action==2&&!last_submit_enabled&&runtime_calls==0);
    c->action=0;draw(c,&ui);assert(!last_submit_enabled&&c->action==0);
    puts("PASS native UI: exact name/account intent, immediate duplicate blocking, no managed calls during draw");
    want_submit=0;c->model.state=IDLE;input_value="Old";draw(c,&ui);assert(!last_submit_enabled);
    input_value="x\ny";draw(c,&ui);assert(!last_submit_enabled);
    c->model.state=PENDING;c->poll_until=GetTickCount64()-1;update(c,0);
    assert(c->model.state==TIMEOUT&&runtime_calls==0);update(c,0);assert(runtime_calls==0);
    c->action=1;update(c,0);assert(runtime_calls==1&&c->model.state==UNAVAILABLE&&!c->model.identity[0]);
    update(c,0);assert(runtime_calls==1);
    want_refresh=1;draw(c,&ui);assert(c->action==1&&!last_submit_enabled);
    puts("PASS native idle/failure/timeout: no automatic request or unbounded polling; refresh is explicit");
    /* Host UnloadIndices revokes non-config scope resources before on_stop. */
    assert(OK(windows.release_window(windows.user,c->window))&&releases==1);
    assert(stop(c,100).code==0&&!c->started&&!c->action&&releases==1&&!c->window.id);
    assert(stop(c,100).code==0&&releases==1);
    unsigned count=draws;draw(c,&ui);update(c,0);assert(draws==count&&runtime_calls==1);
    CabbirdPluginDescriptorV1 descriptor={0};assert(CabbirdPluginEntryV1(NULL).code==1&&CabbirdPluginEntryV1(&descriptor).code==1);
    descriptor.struct_size=sizeof(descriptor);assert(CabbirdPluginEntryV1(&descriptor).code==0);
    assert(!strcmp(descriptor.id.data,"local.name-changer")&&descriptor.on_start&&descriptor.on_update&&descriptor.on_draw);
    void *context=(void*)1;assert(descriptor.on_load(NULL,&context).code==1);
    unload(c);puts("PASS public entry and stop: identity, callbacks, input validation and window ownership");
    return 0;
}
