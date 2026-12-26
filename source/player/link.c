// Plex6 • Plex short PIN, resource selection and session setup.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include "net.h"
#include "link.h"
#include "link_store.h"
#include "json.inc"

enum { ENDPOINTS=12, CREATE_PIN=1, POLL_PIN, RESOURCES, CONNECT };
struct server {
    char id[128], name[112], token[2048], uri[ENDPOINTS][384];
    int rank[ENDPOINTS], count;
};
static struct {
    wchar_t dir[MAX_PATH];
    char account[2048], saved[128], pin[40];
    int choose, failures;
    ULONGLONG expires, due;
    struct server choices[LINK_MAX];
} session;
static struct {
    HANDLE worker;
    volatile LONG cancelled;
    int task, status, count;
    char secret[2048], pin[40], code[5];
    unsigned lifetime;
    struct server servers[LINK_MAX];
    struct pv_config output;
} job;

extern const char *tv_client_id(void);
#ifdef TV_LINK_TEST
// Test-only build. Every service, including server addresses, is pinned
// to a single synthetic local fixture. There is no runtime URL override.
static char loop[64];
int link_test_host(const wchar_t *port)
{
    if (!port || !*port || wcslen(port)>5 || wcsspn(port,L"0123456789")!=wcslen(port)) return 0;
    long n=wcstol(port,NULL,10);
    if (n<1 || n>65535) return 0;
    snprintf(loop,sizeof loop,"http://127.0.0.1:%ld",n);
    return 1;
}
#define PIN_HOST loop
#define LIST_HOST loop
#else
#define PIN_HOST "https://plex.tv"
#define LIST_HOST "https://clients.plex.tv"
#endif

static int token_ok(const char *s)
{
    if (!s || !*s) return 0;
    for (;*s;s++) if ((unsigned char)*s<33 || (unsigned char)*s>126) return 0;
    return 1;
}
static int equal(value field_value,const char *s)
{
    return field_value.p && (size_t)(field_value.end-field_value.p)==strlen(s) &&
        !memcmp(field_value.p,s,strlen(s));
}
static int yes(value obj,const char *key)
{
    value t=field(obj,key);
    return equal(t,"true") || equal(t,"1");
}
static int header(char out[4096],const char *token,int json)
{
    int n=snprintf(out,4096,"X-Plex-Product: Plex6\r\nX-Plex-Version: 0.2.3\r\n"
        "X-Plex-Platform: Windows\r\nX-Plex-Device: PC\r\nX-Plex-Device-Name: Plex6\r\n"
        "X-Plex-Client-Identifier: plex6-%s\r\n%s%s%s%s",tv_client_id(),
        json?"Accept: application/json\r\n":"",token?"X-Plex-Token: ":"",token?token:"",token?"\r\n":"");
    return n>0 && n<4096;
}
static int read_json(document *d,const char *url,int post,const char *token)
{
    uint8_t *data=NULL;
    size_t n=0;
    char h[4096];
    if (!header(h,token,1)) return -1;
    int rc=post?net_post_empty(url,h,&data,&n,32768):net_get(url,h,&data,&n,2*1024*1024,NULL);
    SecureZeroMemory(h,sizeof h);
    if (rc) return rc;
    const char *end=(char *)data+n;
    const char *first=ws((char *)data,end);
    const char *last=skip_value(first,end,0);
    if (!last || ws(last,end)!=end) {
        SecureZeroMemory(data,n); free(data); return -10;
    }
    d->body=(char *)data;
    d->container=(value){first,last};
    return 0;
}
static void release(document *d)
{
    if (d->body) {
        SecureZeroMemory(d->body,(size_t)(d->container.end-d->body));
        free(d->body);
        *d=(document){0};
    }
}
static int pin_response(value v,int creating)
{
    long long id;
    if (!v.p || *v.p!='{') return -10;
    if (creating) {
        long long lifetime=120;
        if (number(field(v,"id"),&id) || id<=0 ||
            string_field(v,"code",job.code,sizeof job.code) || strlen(job.code)!=4) return -10;
        for (int i=0;i<4;i++) if (!isalnum((unsigned char)job.code[i])) return -10;
        if (field(v,"expiresIn").p && number(field(v,"expiresIn"),&lifetime)) return -10;
        if (lifetime<1 || lifetime>86400) return -10;
        snprintf(job.pin,sizeof job.pin,"%lld",id);
        job.lifetime=(unsigned)lifetime;
    } else {
        if (field(v,"id").p && (number(field(v,"id"),&id) || id!=strtoll(job.pin,NULL,10))) return -10;
        value token=field(v,"authToken");
        if (token.p && !equal(token,"null") && !equal(token,"\"\"") &&
            (text(token,job.secret,sizeof job.secret) || !token_ok(job.secret))) return -10;
        if (!job.secret[0] && equal(field(v,"expiresIn"),"0")) return 410;
    }
    return 0;
}
static int permitted(char *uri)
{
    size_t n=strlen(uri);
    while (n && uri[n-1]=='/') uri[--n]=0;
#ifdef TV_LINK_TEST
    return loop[0] && !strcmp(uri,loop);
#else
    if (strncmp(uri,"https://",8) || n<=8 || uri[8]==':') return 0;
    for (const unsigned char *p=(unsigned char *)uri+8;*p;++p)
        if (!isalnum(*p) && !strchr(".-:[]",*p)) return 0;
    return 1;
#endif
}
static int offers_server(const char *s)
{
    while (*s) {
        size_t n=strcspn(s,",");
        if (n==6 && !memcmp(s,"server",6)) return 1;
        s+=n; if (*s) s++;
        while (*s==' ') s++;
    }
    return 0;
}
static int parse_servers(value list)
{
    const char *cursor=NULL; value item;
    if (!list.p || *list.p!='[') return -10;
    while (job.count<LINK_MAX && next(list,&cursor,&item)>0) {
        char provides[256];
        if (string_field(item,"provides",provides,sizeof provides) || !offers_server(provides)) continue;
        struct server *s=&job.servers[job.count];
        SecureZeroMemory(s,sizeof *s);
        if (string_field(item,"accessToken",s->token,sizeof s->token) || !token_ok(s->token) ||
            string_field(item,"clientIdentifier",s->id,sizeof s->id) || !s->id[0] ||
            strspn(s->id,"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_.")!=strlen(s->id))
            continue;
        if (string_field(item,"name",s->name,sizeof s->name)<0 || !s->name[0]) strcpy(s->name,"Plex Media Server");
        const char *p=NULL; value conn;
        while (s->count<ENDPOINTS && next(field(item,"connections"),&p,&conn)>0) {
            char uri[384];
            if (string_field(conn,"uri",uri,sizeof uri) || !permitted(uri)) continue;
            int rank=yes(conn,"relay")?2:yes(conn,"local")?0:1;
            int i=s->count++;
            while (i && s->rank[i-1]>rank) {
                s->rank[i]=s->rank[i-1]; strcpy(s->uri[i],s->uri[i-1]); --i;
            }
            s->rank[i]=rank; strcpy(s->uri[i],uri);
        }
        if (s->count) job.count++;
    }
    return 0;
}
static int match_server(struct server *s)
{
    ULONGLONG started=GetTickCount64();
    for (int i=0;i<s->count;i++) {
        if (InterlockedCompareExchange(&job.cancelled,0,0) || GetTickCount64()-started>30000) break;
        document d={0}; char url[430], id[128];
        snprintf(url,sizeof url,"%s/identity",s->uri[i]);
        // Verify the machine before sending any credential to this endpoint.
        int rc=read_json(&d,url,0,NULL);
        int matched=!rc && !string_field(field(d.container,"MediaContainer"),"machineIdentifier",id,sizeof id)
            && !strcmp(s->id,id);
        release(&d);
        if (!matched) continue;
        strcpy(job.output.base,s->uri[i]);
        job.output.remote=s->rank[i]!=0;
        job.output.relay=s->rank[i]==2;
        if (header(job.output.headers,s->token,0)) return 0;
    }
    return -11;
}
static DWORD WINAPI worker(void *unused)
{
    (void)unused;
    if (job.task==CONNECT) { job.status=match_server(&job.servers[0]); return 0; }
    char url[256];
    if (job.task==RESOURCES)
        snprintf(url,sizeof url,"%s/api/v2/resources?includeHttps=1&includeRelay=1&includeIPv6=1",LIST_HOST);
    else
        snprintf(url,sizeof url,"%s/api/v2/pins%s%s",PIN_HOST,job.task==POLL_PIN?"/":"",job.pin);
    document d={0};
    job.status=read_json(&d,url,job.task==CREATE_PIN,job.task==RESOURCES?job.secret:NULL);
    if (!job.status)
        job.status=job.task==RESOURCES?parse_servers(d.container):pin_response(d.container,job.task==CREATE_PIN);
    release(&d);
    return 0;
}
static void issue(struct link_view *v,const char *message)
{
    v->phase=ISSUE;
    SecureZeroMemory(v->code,sizeof v->code);
    snprintf(v->message,sizeof v->message,"%s",message);
}
static void cancel_worker(void)
{
    if (job.worker) InterlockedExchange(&job.cancelled,1);
}
void link_cancel(struct link_view *v)
{
    cancel_worker();
    SecureZeroMemory(&session,sizeof session);
    SecureZeroMemory(v,sizeof *v);
}
void link_finish(void)
{
    if (job.worker) {
        cancel_worker();
        WaitForSingleObject(job.worker,INFINITE);
        CloseHandle(job.worker);
    }
    SecureZeroMemory(&job,sizeof job);
    SecureZeroMemory(&session,sizeof session);
}
static void launch(struct link_view *v,int task)
{
    job.task=task;
    if (task==POLL_PIN) strcpy(job.pin,session.pin);
    else if (task==RESOURCES) strcpy(job.secret,session.account);
    else if (task==CONNECT) job.servers[0]=session.choices[v->choice];
    job.worker=CreateThread(NULL,0,worker,NULL,0,NULL);
    if (!job.worker) { SecureZeroMemory(&job,sizeof job); issue(v,"Could not start a connection."); }
}
void link_new_code(struct link_view *v)
{
    cancel_worker();
    SecureZeroMemory(session.pin,sizeof session.pin);
    SecureZeroMemory(v->code,sizeof v->code);
    v->phase=CREATING;
    session.failures=0;
}
void link_forget(struct link_view *v)
{
    cancel_worker();
    if (!link_store_clear(session.dir)) { issue(v,"Could not remove the saved link."); return; }
    SecureZeroMemory(session.account,sizeof session.account);
    SecureZeroMemory(session.saved,sizeof session.saved);
    SecureZeroMemory(session.choices,sizeof session.choices);
    SecureZeroMemory(v,sizeof *v);
    link_new_code(v);
}
void link_begin(struct link_view *v,const wchar_t *folder,int choose)
{
    link_cancel(v);
    if (!folder || wcslen(folder)>=MAX_PATH) { issue(v,"Settings path is too long."); return; }
    wcscpy(session.dir,folder);
    session.choose=choose;
    int r=link_store_load(folder,session.account,session.saved,v->profile);
    if (r<0) { v->remembered=1; issue(v,"Saved link is unreadable. Sign out to reset."); }
    else if (!r) link_new_code(v);
    else { v->remembered=1; v->phase=FETCHING; }
}
void link_choose(struct link_view *v)
{
    if (v->phase==PICK && v->choice>=0 && v->choice<v->count) v->phase=CONNECTING;
}

static void consume(struct link_view *v,struct pv_config *out,ULONGLONG t)
{
    int rc=job.status;
    if (job.task==POLL_PIN && (rc==404 || rc==410 || t>=session.expires)) {
        issue(v,"Code expired. Request a new one."); return;
    }
    if (job.task==RESOURCES && rc==401) {
        // Only an explicit unauthorized response invalidates the account.
        link_forget(v);
        return;
    }
    if (rc) {
        if (rc==429) issue(v,"Plex is busy. Wait a minute and retry.");
        else if (rc==-11) issue(v,"Server unreachable. Check secure connections.");
        else if (rc==-10) issue(v,"Unexpected response from Plex.");
        else if (job.task==POLL_PIN && (rc<0 || rc>=500) && ++session.failures<5)
            session.due=t+3000;
        else issue(v,"Cannot reach Plex. Check your connection.");
        return;
    }
    session.failures=0;
    switch (job.task) {
    case CREATE_PIN:
        strcpy(session.pin,job.pin);
        strcpy(v->code,job.code);
        session.expires=t+job.lifetime*1000ULL;
        session.due=t+1000;
        v->phase=CODE;
        break;
    case POLL_PIN: {
        if (!job.secret[0]) { session.due=t+1000; break; }
        GUID profile;
        if (FAILED(CoCreateGuid(&profile))) { issue(v,"Could not create a local profile."); break; }
        memcpy(v->profile,&profile,sizeof profile);
        SecureZeroMemory(v->code,sizeof v->code);
        strcpy(session.account,job.secret);
        v->remembered=1;
        v->failed_save=!link_store_save(session.dir,session.account,"",v->profile);
        v->phase=FETCHING;
        break;
    }
    case RESOURCES: {
        if (!job.count) { issue(v,"No servers with secure access found."); break; }
        memcpy(session.choices,job.servers,sizeof session.choices);
        v->count=job.count;
        int preferred=-1;
        for (int i=0;i<v->count;i++) {
            strcpy(v->names[i],session.choices[i].name);
            if (!strcmp(session.saved,session.choices[i].id)) preferred=i;
        }
        v->choice=preferred<0?0:preferred;
        v->phase=!session.choose && (v->count==1 || preferred>=0)?CONNECTING:PICK;
        break;
    }
    case CONNECT:
        *out=job.output;
        v->failed_save=!link_store_save(session.dir,session.account,session.choices[v->choice].id,v->profile);
        SecureZeroMemory(session.account,sizeof session.account);
        SecureZeroMemory(session.choices,sizeof session.choices);
        v->phase=READY;
        break;
    }
}

int link_tick(struct link_view *v,struct pv_config *out)
{
    int changed=0;
    ULONGLONG t=GetTickCount64();
    if (job.worker && WaitForSingleObject(job.worker,0)==WAIT_OBJECT_0) {
        CloseHandle(job.worker); job.worker=NULL;
        if (!job.cancelled) consume(v,out,t);
        SecureZeroMemory(&job,sizeof job);
        changed=1;
    }
    if (v->phase==CODE) {
        if (t>=session.expires) { cancel_worker(); issue(v,"Code expired. Request a new one."); return 1; }
        int left=(int)((session.expires-t+999)/1000);
        if (left!=v->seconds) { v->seconds=left; changed=1; }
    }
    if (!job.worker) {
        int task=v->phase==CREATING?CREATE_PIN:v->phase==CODE && t>=session.due?POLL_PIN:
            v->phase==FETCHING?RESOURCES:v->phase==CONNECTING?CONNECT:0;
        if (task) { launch(v,task); if (!job.worker) changed=1; }
    }
    return changed;
}
