#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "y_.h"
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#else
#include <process.h>
#endif
#ifndef GY_Y_PROJECT_ROOT
#define GY_Y_PROJECT_ROOT "."
#endif
#ifndef GY_Y_RUNTIME_ARCHIVE
#define GY_Y_RUNTIME_ARCHIVE "build/libyruntime.a"
#endif
#ifndef GY_Y_SYSTEM_RUNTIME_ARCHIVE
#define GY_Y_SYSTEM_RUNTIME_ARCHIVE "/usr/ylib/runtime/libyruntime.a"
#endif
#ifndef GY_Y_SYSTEM_INCLUDE_DIR
#define GY_Y_SYSTEM_INCLUDE_DIR "/usr/include/y_"
#endif
#define MAX_INPUTS 128
#define MAX_FLAGS 64

#define DRIVER_NAME "gyy"
#define DRIVER_VERSION "gyy 0.4.0 (Y_ multi-file native compiler)"
#define DEFAULT_COMPILER_ENV "LLVM_CLANG"
#define COMPILER_OPTION "--clang"
#define DEFAULT_COMPILER "clang"

static void usage(FILE *f) {
    fputs("gyy - Y_ native compiler (Clang backend)\n"
          "Usage: " DRIVER_NAME " <main.ysrc> [module.ysrc|module.hly|module.yaq ...] [options]\n"
          "       " DRIVER_NAME " <input.ll> [-o output] [-O0|-O1|-O2|-O3]\n"
          "Options: --check, -c, -o FILE, " COMPILER_OPTION " PATH, -O0..-O3, -Wall, -Wextra,\n"
          "         --optimize=0..3, --warn-all, --warn-extra, --debug-info,\n"
          "         --module builds a loadable Y_ module (.ysrm); -c emits a relocatable object file\n"
          "         -Wpedantic, -Werror, -Wno-WARNING, -Werror=WARNING, -g\n"
          "Modules share one environment and are linked into one executable.\n", f);
}
static char *dupstr(const char *s) {
    size_t n=strlen(s)+1; char *p=malloc(n); if(p) memcpy(p,s,n); return p;
}
static char *join(const char *a,const char *b) {
    size_t n=strlen(a)+strlen(b)+2; char *p=malloc(n);
    if(p) snprintf(p,n,"%s/%s",a,b);
    return p;
}
static char *default_output(const char *s) {
    const char *b=s; for(const char*p=s;*p;++p)if(*p=='/'||*p=='\\')b=p+1;
    char *r=dupstr(b); if(!r)return NULL; char*d=strrchr(r,'.');if(d&&d!=r)*d=0;return r;
}
static int has_extension(const char *path,const char *ext) {
    size_t a=strlen(path),b=strlen(ext); return a>=b && strcmp(path+a-b,ext)==0;
}
static char *read_source(const char *path) {
    FILE*f=fopen(path,"rb");
    if(!f){fprintf(stderr,"%s: error: %s\n",path,strerror(errno));return NULL;}
    if(fseek(f,0,SEEK_END)){fprintf(stderr,"%s: error: cannot seek source file\n",path);fclose(f);return NULL;}
    long n=ftell(f);
    if(n<0||fseek(f,0,SEEK_SET)){fprintf(stderr,"%s: error: cannot read source size\n",path);fclose(f);return NULL;}
    char*s=malloc((size_t)n+1);if(!s){fclose(f);fprintf(stderr,"gyy: error: out of memory\n");return NULL;}
    size_t got=fread(s,1,(size_t)n,f);
    if(got!=(size_t)n&&ferror(f)){free(s);fclose(f);fprintf(stderr,"%s: error: failed while reading source\n",path);return NULL;}
    s[got]=0;fclose(f);return s;
}
static const char *find_runtime_archive(void) {
    const char *override = getenv("Y_RUNTIME_ARCHIVE");
    FILE *archive = override && *override ? fopen(override, "rb") : NULL;
    if (archive) {
        fclose(archive);
        return override;
    }
    archive = fopen(GY_Y_RUNTIME_ARCHIVE, "rb");
    if (archive) {
        fclose(archive);
        return GY_Y_RUNTIME_ARCHIVE;
    }
    archive = fopen(GY_Y_SYSTEM_RUNTIME_ARCHIVE, "rb");
    if (archive) {
        fclose(archive);
        return GY_Y_SYSTEM_RUNTIME_ARCHIVE;
    }
    return NULL;
}
static char *find_runtime_include(void) {
    const char *override = getenv("Y_RUNTIME_INCLUDE_DIR");
    if (override && *override) {
        size_t n = strlen(override) + sizeof("/y_.h");
        char *header = malloc(n);
        if (!header) return NULL;
        snprintf(header, n, "%s/y_.h", override);
        FILE *file = fopen(header, "rb");
        free(header);
        if (!file) return NULL;
        fclose(file);
        return dupstr(override);
    }
    size_t length = strlen(GY_Y_PROJECT_ROOT) + sizeof("/src");
    char *local = malloc(length);
    if (!local) return NULL;
    snprintf(local, length, "%s/src", GY_Y_PROJECT_ROOT);
    size_t header_length = strlen(local) + sizeof("/y_.h");
    char *header = malloc(header_length);
    if (!header) {
        free(local);
        return NULL;
    }
    snprintf(header, header_length, "%s/y_.h", local);
    FILE *file = fopen(header, "rb");
    free(header);
    if (file) {
        fclose(file);
        return local;
    }
    free(local);
    file = fopen(GY_Y_SYSTEM_INCLUDE_DIR "/y_.h", "rb");
    if (!file) return NULL;
    fclose(file);
    return dupstr(GY_Y_SYSTEM_INCLUDE_DIR);
}
static int write_c_string(FILE*f,const char*s) {
    if(fputc('"',f)==EOF)return 0;
    for(const unsigned char*p=(const unsigned char*)s;*p;++p)
        if(fprintf(f,"\\%03o",(unsigned)*p)<0)return 0;
    return fputc('"',f)!=EOF;
}
static int wrapper_file(const char*path,char **sources,char **inputs,size_t count,size_t entry,int is_module) {
    FILE*f=fopen(path,"wb");
    if(!f){fprintf(stderr,"gyy: error: cannot create %s: %s\n",path,strerror(errno));return 0;}
    int ok=fputs("#include \"y_.h\"\n#include <stddef.h>\n",f)>=0;
    for(size_t i=0;i<count&&ok;++i)
        ok=fprintf(f,"static const char y_source_%lu[] = ",(unsigned long)i)>=0
            &&write_c_string(f,sources[i])&&fputs(";\n",f)>=0;
    if(ok) ok=fputs("static const char *const y_sources[] = {",f)>=0;
    for(size_t i=0;i<count&&ok;++i) ok=fprintf(f,"%sy_source_%lu",i?",":"",(unsigned long)i)>=0;
    if(ok) ok=fputs("};\nstatic const char *const y_paths[] = {",f)>=0;
    for(size_t i=0;i<count&&ok;++i) ok=write_c_string(f,inputs[i])&&fputc(',',f)!=EOF;
    if (is_module && ok) {
        ok = fputs("};\n#ifdef _WIN32\n#define Y_MODULE_EXPORT __declspec(dllexport)\n#else\n#define Y_MODULE_EXPORT __attribute__((visibility(\"default\")))\n#endif\n", f) >= 0;
        if (ok) ok = fputs("Y_MODULE_EXPORT unsigned int y_module_abi_version(void) { return 1u; }\nY_MODULE_EXPORT const char *y_module_name(void) { return ", f) >= 0
            && write_c_string(f, inputs[entry])
            && fputs("; }\nY_MODULE_EXPORT int y_module_run(void) { return y_program_run_sources(y_sources, y_paths, ", f) >= 0
            && fprintf(f, "%lu, %lu); }\n", (unsigned long)count, (unsigned long)entry) >= 0;
    } else if (ok) {
        ok = fprintf(f,"};\nint main(void) { return y_program_run_sources(y_sources, y_paths, %lu, %lu); }\n",
                     (unsigned long)count,(unsigned long)entry)>=0;
    }
    if(fclose(f))ok=0;
    return ok;
}
static int run(char *const argv[]) {
#ifndef _WIN32
    pid_t pid=fork();
    if(pid<0){fprintf(stderr,"gyy: error: cannot start Clang: %s\n",strerror(errno));return 127;}
    if(pid==0){execvp(argv[0],argv);fprintf(stderr,"gyy: error: cannot execute %s: %s\n",argv[0],strerror(errno));_exit(127);}
    int status=0;
    if(waitpid(pid,&status,0)<0){fprintf(stderr,"gyy: error: waiting for Clang failed: %s\n",strerror(errno));return 127;}
    if(WIFEXITED(status))return WEXITSTATUS(status);
    if(WIFSIGNALED(status))return 128+WTERMSIG(status);
    return 1;
#else
    intptr_t status=_spawnvp(_P_WAIT,argv[0],(const char * const *)argv);
    if(status==-1){fprintf(stderr,"gyy: error: cannot execute %s: %s\n",argv[0],strerror(errno));return 127;}
    return (int)status;
#endif
}
static int check_sources(char **inputs, size_t count) {
    char *owned[MAX_INPUTS] = {0};
    const char *sources[MAX_INPUTS];
    const char *paths[MAX_INPUTS];
    size_t entry = SIZE_MAX;
    for (size_t i = 0; i < count; ++i) {
        if (has_extension(inputs[i], ".ll")) {
            fprintf(stderr, "gyy: error: --check accepts Y_ source files, not '%s'\n", inputs[i]);
            goto fail;
        }
        if (!has_extension(inputs[i], ".ysrc") &&
            !has_extension(inputs[i], ".hly") &&
            !has_extension(inputs[i], ".yaq")) {
            fprintf(stderr, "gyy: error: unsupported source file '%s' for --check\n", inputs[i]);
            goto fail;
        }
        if (entry == SIZE_MAX && has_extension(inputs[i], ".ysrc")) entry = i;
        owned[i] = read_source(inputs[i]);
        if (!owned[i]) goto fail;
        sources[i] = owned[i];
        paths[i] = inputs[i];
    }
    if (entry == SIZE_MAX) {
        fputs("gyy: error: --check requires at least one .ysrc entry file\n", stderr);
        goto fail;
    }
    {
        int result = y_program_check_sources(sources, paths, count, entry);
        for (size_t i = 0; i < count; ++i) free(owned[i]);
        return result;
    }
fail:
    for (size_t i = 0; i < count; ++i) free(owned[i]);
    return 2;
}

static int compile(const char*clang,const char*out,const char*opt,char **inputs,
                   size_t count,int is_ir,int compile_only,int is_module,const char **warnings,size_t warning_count,int debug) {
    char *sources[MAX_INPUTS]={0};
    char *wrapper=NULL;
    size_t entry=0;
    if(!is_ir) {
        size_t main_count=0;
        for(size_t i=0;i<count;++i) if(has_extension(inputs[i],".ysrc")){if(main_count==0)entry=i;++main_count;}
        if(main_count==0){fputs("gyy: error: expected at least one .ysrc entry file\n",stderr);return 2;}
        for(size_t i=0;i<count;++i){sources[i]=read_source(inputs[i]);if(!sources[i])goto fail;}
        const char *source_paths[MAX_INPUTS];
        for(size_t i=0;i<count;++i) source_paths[i]=inputs[i];
        int diagnostics=y_program_check_sources((const char *const *)sources,source_paths,count,entry);
        if(diagnostics!=0) {
            for(size_t i=0;i<count;++i) free(sources[i]);
            return diagnostics;
        }
    }
    if(!is_ir) {
        size_t n=strlen(out)+16;wrapper=malloc(n);
        if(!wrapper){fprintf(stderr,"gyy: error: out of memory\n");goto fail;}
        snprintf(wrapper,n,"%s.gyy.c",out);
        if(!wrapper_file(wrapper,sources,inputs,count,entry,is_module))goto fail;
    }
    char *inc=find_runtime_include();
    const char *runtime_archive = (!is_ir && !compile_only) ? find_runtime_archive() : NULL;
    if(!inc || (!is_ir && !compile_only && !runtime_archive)){
        if (!inc) fprintf(stderr,"gyy: error: out of memory\n");
        else fprintf(stderr,"gyy: error: Y_ runtime archive not found; build the project or install libyruntime.a under /usr/ylib/runtime\n");
        free(inc);
        goto fail;
    }
    char *args[256];size_t a=0;
    args[a++]=(char*)clang;args[a++]="-fdiagnostics-show-option";
    args[a++]="-std=c11";args[a++]="-Wall";args[a++]="-Wextra";args[a++]="-Wpedantic";
    args[a++]=(char*)opt;if(debug)args[a++]="-g";
    if (is_module) { args[a++]="-shared";
#ifndef _WIN32
        args[a++]="-fPIC";
#endif
    }
    for(size_t i=0;i<warning_count;++i)args[a++]=(char*)warnings[i];
    if(!is_ir) {
        args[a++]="-I";args[a++]=inc;
        args[a++]=wrapper;
        if(!compile_only){args[a++]=(char*)runtime_archive;args[a++]="-lm";}
    } else args[a++]=inputs[0];
    if(compile_only)args[a++]="-c";
    args[a++]="-o";args[a++]=(char*)out;args[a]=NULL;
    int result=run(args);
    if(wrapper)remove(wrapper);
    free(inc);
    for(size_t i=0;i<count;++i)free(sources[i]);
    free(wrapper);
    return result;
fail:
    if(wrapper){remove(wrapper);free(wrapper);}
    for(size_t i=0;i<count;++i)free(sources[i]);
    return 2;
}
int main(int argc,char**argv) {
    const char*clang=getenv(DEFAULT_COMPILER_ENV),*opt="-O0",*outarg=NULL;
    char *inputs[MAX_INPUTS];size_t count=0;int check_only=0,compile_only=0,is_module=0;
    const char *warnings[MAX_FLAGS];size_t warning_count=0;int debug=0;
    if(!clang||!*clang)clang=DEFAULT_COMPILER;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){usage(stdout);return 0;}
        else if(!strcmp(argv[i],"--version")){puts(DRIVER_VERSION);return 0;}
        else if(!strcmp(argv[i],"--check"))check_only=1;
        else if(!strcmp(argv[i],"-c"))compile_only=1;
        else if(!strcmp(argv[i],"--module"))is_module=1;
        else if(!strcmp(argv[i],"-o")){if(++i>=argc){fputs("gyy: error: missing filename after -o\n",stderr);return 2;}outarg=argv[i];}
        else if(!strcmp(argv[i],COMPILER_OPTION)){if(++i>=argc){fputs("gyy: error: missing path after --clang\n",stderr);return 2;}clang=argv[i];}
        else if(!strncmp(argv[i],"-O",2)){if(strcmp(argv[i],"-O0")&&strcmp(argv[i],"-O1")&&strcmp(argv[i],"-O2")&&strcmp(argv[i],"-O3")){fprintf(stderr,"gyy: error: invalid optimization option '%s'\n",argv[i]);return 2;}opt=argv[i];}
        else if(!strncmp(argv[i],"--optimize=",11)){const char *level=argv[i]+11;static char native_opt[4];if(strlen(level)!=1||level[0]<'0'||level[0]>'3'){fprintf(stderr,"gyy: error: invalid Y_ optimization option '%s'\n",argv[i]);return 2;}snprintf(native_opt,sizeof(native_opt),"-O%c",level[0]);opt=native_opt;}
        else if(!strcmp(argv[i],"--warn-all")){if(warning_count==MAX_FLAGS){fputs("gyy: error: too many warning options\n",stderr);return 2;}warnings[warning_count++]="-Wall";}
        else if(!strcmp(argv[i],"--warn-extra")){if(warning_count==MAX_FLAGS){fputs("gyy: error: too many warning options\n",stderr);return 2;}warnings[warning_count++]="-Wextra";}
        else if(!strcmp(argv[i],"-g")||!strcmp(argv[i],"--debug-info"))debug=1;
        else if(!strcmp(argv[i],"-Wall")||!strcmp(argv[i],"-Wextra")||!strcmp(argv[i],"-Wpedantic")||!strcmp(argv[i],"-Werror")||!strncmp(argv[i],"-Wno-",5)||!strncmp(argv[i],"-Werror=",8)) {
            if(warning_count==MAX_FLAGS){fputs("gyy: error: too many warning options\n",stderr);return 2;}
            warnings[warning_count++]=argv[i];
        }
        else if(argv[i][0]=='-'){fprintf(stderr,"gyy: error: unrecognized command-line option '%s'\n",argv[i]);return 2;}
        else {
            if(count==MAX_INPUTS){fputs("gyy: error: too many input files\n",stderr);return 2;}
            if(!has_extension(argv[i],".ysrc")&&!has_extension(argv[i],".hly")&&!has_extension(argv[i],".yaq")&&!has_extension(argv[i],".ll")&&!has_extension(argv[i],".o")) {
                fprintf(stderr,"gyy: error: unsupported input file type '%s'\n",argv[i]);return 2;
            }
            inputs[count++]=argv[i];
        }
    }
    if(count==0){usage(stderr);return 2;}
    if (is_module && (check_only || compile_only)) { fputs("gyy: error: --module cannot be combined with --check or -c\n", stderr); return 2; }
    int is_ir=has_extension(inputs[0],".ll");
    if (is_module && is_ir) { fputs("gyy: error: --module requires Y_ source files, not LLVM IR\n", stderr); return 2; }
    if(has_extension(inputs[0],".o")){
        if(is_module||count!=1||check_only||compile_only){
            fputs("gyy: error: object input must be linked alone without -c or --check\n",stderr);
            return 2;
        }
        char *inc=find_runtime_include();
        const char *runtime_archive=find_runtime_archive();
        if(!inc||!runtime_archive){
            fprintf(stderr,"gyy: error: Y_ runtime archive not found; build the project or install libyruntime.a under /usr/ylib/runtime\n");
            free(inc);
            return 2;
        }
        char *args[32];size_t a=0;
        args[a++]=(char*)clang;args[a++]="-I";args[a++]=inc;
        args[a++]=inputs[0];args[a++]=(char*)runtime_archive;args[a++]="-lm";
        args[a++]="-o";
        char *owned_obj=NULL;
        if(!outarg){owned_obj=default_output(inputs[0]);outarg=owned_obj;}
        args[a++]=(char*)outarg;args[a]=NULL;
        int rc=run(args);
        free(inc);free(owned_obj);
        return rc;
    }
    if(is_ir&&count!=1){fputs("gyy: error: LLVM IR input cannot be mixed with Y_ source modules\n",stderr);return 2;}
    if(!is_ir) for(size_t i=0;i<count;++i) if(has_extension(inputs[i],".ll")) {
        fprintf(stderr,"gyy: error: cannot mix LLVM IR and Y_ source input '%s'\n",inputs[i]);return 2;
    }
    if(check_only) return check_sources(inputs, count);
    char *owned=NULL;
    if(!outarg){owned=default_output(inputs[0]);outarg=owned; if (is_module && owned) { size_t n=strlen(owned)+6; char *mod=malloc(n); if(!mod){free(owned);return 2;} snprintf(mod,n,"%s.ysrm",owned); free(owned); owned=mod; outarg=owned; }}
    if(!outarg){fputs("gyy: error: unable to determine output filename\n",stderr);return 2;}
    if(is_module && !has_extension(outarg,".ysrm")){fputs("gyy: error: --module output must use the .ysrm extension\\n",stderr);free(owned);return 2;}
    if(compile_only&&!has_extension(outarg,".o")){size_t n=strlen(outarg)+3;char *obj=malloc(n);if(!obj){free(owned);return 2;}snprintf(obj,n,"%s.o",outarg);free(owned);owned=obj;outarg=owned;}
    int result=compile(clang,outarg,opt,inputs,count,is_ir,compile_only,is_module,warnings,warning_count,debug);
    free(owned);return result;
}
