#include "goldenaxe_options.h"
#include "goldenaxe_hd_pack.h"
#include "goldenaxe_video.h"
#include <stdio.h>
#include <string.h>

static char s_path[1024],s_error[160];
/* Spawn range changes simulation, so it is in the shared session seal.
 * Adopting the host's value does not overwrite the local preference file. */
static const char s_prefix[]="ga.spawn_range=";
static int s_boss_ai_watchdog;
static int s_hd_pack_on;
static char s_hd_pack_path[1024];
/* Hook A (hand-written VBlank RAM writes, drift). OFF by default: only the
 * recompiled ROM code may touch game RAM. Kept for BlastEm comparison and as
 * an emergency switch ("legacy_hook_a=1" in goldenaxe-video.ini). */
static int s_legacy_hook_a;
int goldenaxe_boss_ai_watchdog_enabled(void){return s_boss_ai_watchdog;}
int goldenaxe_legacy_hook_a_enabled(void){return s_legacy_hook_a;}
void goldenaxe_config_image(char *out, size_t cap)
{
    snprintf(out,cap,"%s%s",s_prefix,goldenaxe_video_spawn_mode());
}
int goldenaxe_config_adopt(const char *line)
{
    if(strncmp(line,s_prefix,sizeof s_prefix-1))return 0;
    return goldenaxe_video_set_spawn(line+sizeof s_prefix-1)?0:-1;
}
void goldenaxe_load_settings(const char *path)
{
    snprintf(s_path,sizeof s_path,"%s",path?path:"");
    char *a=strrchr(s_path,'/'),*b=strrchr(s_path,'\\');
    char *sep=!a?b:!b?a:a>b?a:b;
    size_t offset=sep?(size_t)(sep+1-s_path):0;
    snprintf(s_path+offset,sizeof s_path-offset,"goldenaxe-video.ini");
    s_boss_ai_watchdog=0;
    s_legacy_hook_a=0;
    s_hd_pack_on=0; s_hd_pack_path[0]='\0';
    goldenaxe_hd_pack_reset();
    goldenaxe_video_set_spawn("original");
    FILE *f=fopen(s_path,"r");
    if (!f) return;
    char line[128],value[32];
    while(fgets(line,sizeof line,f))
        if(sscanf(line,"spawn_range=%31s",value)==1) goldenaxe_video_set_spawn(value);
        else if(sscanf(line,"boss_ai_watchdog=%31s",value)==1) s_boss_ai_watchdog=(value[0]=='1'||value[0]=='y'||value[0]=='Y');
        else if(sscanf(line,"legacy_hook_a=%31s",value)==1) s_legacy_hook_a=(value[0]=='1'||value[0]=='y'||value[0]=='Y');
        else if(sscanf(line,"hd_pack_on=%31s",value)==1) s_hd_pack_on=(value[0]=='1'||value[0]=='y'||value[0]=='Y');
        else if(sscanf(line,"hd_pack=%1023s",s_hd_pack_path)==1) {
            char *a=strrchr(s_path,'/'),*b=strrchr(s_path,'\\');
            char *sep=!a?b:!b?a:a>b?a:b;
            if(sep && strchr(s_hd_pack_path,'/')==NULL && strchr(s_hd_pack_path,'\\')==NULL){
                size_t d=(size_t)(sep+1-s_path);
                char rel[1024]; snprintf(rel,sizeof rel,"%s",s_hd_pack_path);
                snprintf(s_hd_pack_path,sizeof s_hd_pack_path,"%.*s%s",(int)d,s_path,rel);
            }
        }
    goldenaxe_hd_pack_set_enabled(0);
    if(s_hd_pack_on && s_hd_pack_path[0] && goldenaxe_hd_pack_load(s_hd_pack_path))
        goldenaxe_hd_pack_set_enabled(1);
    fclose(f);
}
#if RECOMP_LAUNCHER
#include "recomp_launcher.h"
static const RecompLauncherCModProvider *s_base;
#define COPY(dst,src) snprintf(dst,sizeof(dst),"%s",src)
static int owns(const char *p,const char *f)
{ return p&&f&&!strcmp(p,"custom-widescreen")&&!strcmp(f,"widescreen"); }
static int package_get(void *ctx,int i,RecompLauncherCModPackage *out)
{
    (void)ctx;
    int ok=s_base->package_get(s_base->ctx,i,out);
    if(ok && !strcmp(out->id,"custom-widescreen")) {
        out->option_count=2;
        COPY(out->description,"Wider Golden Axe scenery and actors without stretching. Off by default; enable to replace the original 4:3 view.");
    }
    return ok;
}
static int feature_get(void *ctx,int i,RecompLauncherCModFeature *out)
{
    (void)ctx;
    int ok=s_base->feature_get(s_base->ctx,i,out);
    if(ok && owns(out->package_id,out->id)) {
        out->option_count=2;
        COPY(out->description,"Draw the wider Golden Axe world without stretching. Adaptive fits the window; fixed ratios are also available.");
        COPY(out->status,out->enabled?"Enabled":"Disabled (original 4:3 view)");
    }
    return ok;
}
static int option_get(void *ctx,const char *p,const char *f,int i,RecompLauncherCModOption *out)
{
    (void)ctx;
    if(!owns(p,f)||i!=1) return s_base->feature_option_get(s_base->ctx,p,f,i,out);
    if(!out)return 0;
    memset(out,0,sizeof *out);out->type=RECOMP_MOD_OPTION_CHOICE;out->step=1;out->choice_count=2;
    COPY(out->id,"spawn-range");COPY(out->label,"Enemy activation");
    COPY(out->description,"Original (default) keeps the original spawn positions and never changes game RAM. Expanded is a gameplay mod: enemies enter from the wider screen edge, so they do not appear in view.");
    COPY(out->value,goldenaxe_video_spawn_mode());COPY(out->default_value,"original");return 1;
}
static int choice_get(void *ctx,const char *p,const char *f,const char *o,int i,RecompLauncherCModChoice *out)
{
    (void)ctx;
    if(!owns(p,f)||!o||strcmp(o,"spawn-range"))return s_base->feature_choice_get(s_base->ctx,p,f,o,i,out);
    if(!out||i<0||i>1)return 0;
    memset(out,0,sizeof *out);
    COPY(out->value,i?"original":"expanded");COPY(out->label,i?"Original Spawn Range":"Expanded Spawn Range");return 1;
}
static int set_option(void *ctx,const char *p,const char *f,const char *o,const char *v)
{
    (void)ctx;
    if(owns(p,f)&&o&&!strcmp(o,"spawn-range"))return goldenaxe_video_set_spawn(v);
    return s_base->feature_set_option(s_base->ctx,p,f,o,v);
}
static int commit(void *ctx,const char *image)
{
    (void)ctx;s_error[0]=0;
    if(!s_base->commit(s_base->ctx,image))return 0;
    FILE *f=fopen(s_path,"w");
    if(!f){COPY(s_error,"Unable to save Golden Axe mod settings");return 0;}
    int ok=fprintf(f,"spawn_range=%s\n",goldenaxe_video_spawn_mode())>0;
    if(ferror(f))ok=0;
    if(fclose(f))ok=0;
    if(!ok)COPY(s_error,"Unable to save Golden Axe mod settings");
    return ok;
}
static const char *last_error(void *ctx)
{ (void)ctx;return s_error[0]?s_error:s_base->last_error(s_base->ctx); }
const RecompLauncherCModProvider *goldenaxe_mods(const RecompLauncherCModProvider *base)
{
    static RecompLauncherCModProvider provider;
    if(!base)return NULL;
    s_base=base;provider=*base;
    provider.package_get=package_get;provider.feature_get=feature_get;
    provider.feature_option_get=option_get;provider.feature_choice_get=choice_get;
    provider.feature_set_option=set_option;
    provider.commit=commit;provider.last_error=last_error;
    return &provider;
}
#else
const struct RecompLauncherCModProvider *goldenaxe_mods(const struct RecompLauncherCModProvider *base) { return base; }
#endif
