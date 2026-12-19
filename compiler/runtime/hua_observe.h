/* Enabled only by the observation build. No user values are recorded. */
#include <inttypes.h>
static uint64_t obs_allocations;
static int obs_profile;
static const char *obs_mode, *obs_rule;
typedef struct { const char *name; uint64_t calls, ticks, allocs; } HuaProfile;
static HuaProfile *obs_rows;
static size_t obs_count, obs_cap;
typedef struct { clock_t start; uint64_t allocs; size_t row; } HuaFrame;
static HuaFrame *obs_frames;
static size_t obs_depth;
static void obs_report(void) {
    for (size_t i=0; i<obs_count; ++i) {
        HuaProfile *r=obs_rows+i;
        fprintf(stderr,"profile %s calls=%" PRIu64 " inclusive_cpu_ms=%.3f allocations=%" PRIu64 "\n",
            r->name,r->calls,1000.0*(double)r->ticks/CLOCKS_PER_SEC,r->allocs);
    }
    free(obs_frames);
    free(obs_rows);
}
static int obs_selected(const char *name) {
    if (!obs_rule || !*obs_rule) return 1;
    const char *shortname=strrchr(name,'.');
    shortname=shortname ? shortname+1 : name;
    size_t n=strcspn(name," "), m=strcspn(shortname," "), k=strlen(obs_rule);
    return (k==m && !strncmp(shortname,obs_rule,k)) || (k==n && !strncmp(name,obs_rule,k));
}
static void *obs_grow(void *old, size_t n) {
    void *p=realloc(old,n);
    if (!p) { fputs("observer out of memory\n",stderr); exit(1); }
    return p;
}
void hua_observe_enter(const char *name) {
    if (!obs_mode) {
        obs_mode=getenv("HUA_OBSERVE_MODE");
        if (!obs_mode) obs_mode="";
        obs_rule=getenv("HUA_OBSERVE_RULE");
        obs_profile=!strcmp(obs_mode,"profile");
        atexit(obs_report);
    }
    if (obs_profile) {
        if ((size_t)hua_depth>obs_depth) {
            obs_depth=(size_t)hua_depth*2;
            obs_frames=obs_grow(obs_frames,obs_depth*sizeof(*obs_frames));
        }
        HuaFrame *f=obs_frames+hua_depth-1;
        f->row=SIZE_MAX;
        if (!obs_selected(name)) return;
        size_t i=0;
        while (i<obs_count && strcmp(obs_rows[i].name,name)) ++i;
        if (i==obs_count) {
            if (obs_count==obs_cap) {
                obs_cap=2*obs_cap+16;
                obs_rows=obs_grow(obs_rows,obs_cap*sizeof(*obs_rows));
            }
            obs_rows[i]=(HuaProfile){name,0,0,0};
            obs_count++;
        }
        obs_rows[i].calls++;
        f->row=i; f->start=clock(); f->allocs=obs_allocations;
    } else if (obs_selected(name)) {
        if (!strcmp(obs_mode,"trace"))
            fprintf(stderr,"enter %lld %s\n",(long long)hua_depth,name);
        if (!strcmp(obs_mode,"debug")) {
            char line[80];
            fprintf(stderr,"break %s [continue/stack/quit]\n",name);
            while (fgets(line,sizeof line,stdin)) {
                if (*line=='q') exit(130);
                if (*line!='s') break;
                for (int64_t j=hua_depth;j>0;--j) fprintf(stderr,"  %s\n",hua_rule_stack[j-1]);
            }
        }
    }
}
void hua_observe_leave(void) {
    if (obs_profile && hua_depth>0) {
        HuaFrame *f=obs_frames+hua_depth-1;
        if (f->row!=SIZE_MAX) {
            obs_rows[f->row].ticks+=(uint64_t)(clock()-f->start);
            obs_rows[f->row].allocs+=obs_allocations-f->allocs;
        }
    } else if (obs_mode && hua_depth>0 && !strcmp(obs_mode,"trace") && obs_selected(hua_rule_stack[hua_depth-1])) {
        fprintf(stderr,"leave %lld %s\n",(long long)hua_depth,hua_rule_stack[hua_depth-1]);
    }
}
static void obs_stack(void) {
    for (int64_t i=hua_depth;i>0 && i>hua_depth-64;--i)
        fprintf(stderr,"  at %s\n",hua_rule_stack[i-1]);
}
