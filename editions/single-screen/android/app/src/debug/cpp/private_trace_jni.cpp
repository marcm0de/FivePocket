#include <jni.h>
#include <android/dlext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <algorithm>
#include <android/log.h>
#include "native_gamepad_snapshot.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "private_trace_arguments.h"
#include "private_frame_surface.h"
#include "play_mode_gate.h" // Update 1 (Sandbox): the play mode, handed to the game code before it starts
#include "private_process.h" // which process the loader serves: the app's own package (2026-11-24)
#include "rumble_port.h" // Update 1 haptics: the library's rumble exports for the app's haptics thread
#include <android/native_window_jni.h>
#if RECOMP_TURNIP
#include <sys/system_properties.h>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include "turnip_choice.h" // the Turnip default-on path (debug builds)
#endif

namespace {
#if RECOMP_TURNIP
// Turnip default-on path (lead 2026-11-24; RECOMP_TURNIP builds only). The choice (turnip_choice.h). When Turnip is chosen the probe
// library (libturnip_probe.so: libadrenotools + the chosen driver) opens it before the game library, and the handle goes to the game
// library's recomp_vk_loader_v1 before its entry point; without that hook, or with no handle, the system driver stays.
// Fork (2026-11-30): the player's setting (settings/gpu-driver.txt), the player's own driver (files/turnip/custom/), the Duo's
// Adreno 722, and a guard against a driver that stops the game at its start (files/turnip/start-pending.txt, failed.txt).
std::string readSmall(const std::string& file){
    std::string out;FILE* f=std::fopen(file.c_str(),"re");if(!f)return out;
    char buffer[512];const std::size_t n=std::fread(buffer,1,sizeof buffer-1,f);std::fclose(f);
    out.assign(buffer,n);return out;
}
bool writeSmall(const std::string& file,const char* text){
    FILE* f=std::fopen(file.c_str(),"we");if(!f)return false;
    const bool ok=std::fputs(text,f)>=0;return std::fclose(f)==0 && ok;
}
// GpuCheck's probe line, kept by the launcher (GpuCheck.KEEP): "... device_id=<n> ... device=<name>".
void gpuProbe(const std::string& files,std::uint32_t& deviceId,std::string& name){
    const std::string line=readSmall(files+"/turnip/gpu-probe.txt");
    const auto id=line.find(" device_id=");
    if(id!=std::string::npos)deviceId=static_cast<std::uint32_t>(std::strtoul(line.c_str()+id+11,nullptr,10));
    const auto dev=line.find(" device=");
    if(dev!=std::string::npos){name=line.substr(dev+8);while(!name.empty() && (name.back()=='\n' || name.back()=='\r'))name.pop_back();}
}
std::string nativeDir(){
    Dl_info info{};
    if(!dladdr(reinterpret_cast<void*>(&nativeDir),&info) || !info.dli_fname)return {};
    std::string p=info.dli_fname;const auto slash=p.rfind('/');
    return slash==std::string::npos?std::string{}:p.substr(0,slash+1);
}
std::string turnipPending; // the start-pending marker of this start (empty: none written)
std::string turnipLastStart; // files/turnip/last-start.txt of this start (empty: Turnip was not chosen)
void turnipStarted(){ // the game got past its start: the guard's marker goes (from the timer, or when the entry returns)
    static std::atomic_flag done=ATOMIC_FLAG_INIT;
    if(turnipPending.empty() || done.test_and_set())return;
    ::unlink(turnipPending.c_str());
    __android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace","TURNIP_GUARD cleared");
}
void* turnipOpenChosen(const std::string& files){
    char soc[PROP_VALUE_MAX]={},platform[PROP_VALUE_MAX]={};
    __system_property_get("ro.soc.model",soc);
    __system_property_get("ro.board.platform",platform);
    const std::string turnipDir=files+"/turnip/";
    const std::string bundledDir=nativeDir();
    const std::string customDir=turnipDir+"custom/";
    std::uint32_t deviceId=0;std::string gpuName;gpuProbe(files,deviceId,gpuName);
    std::string kgsl=readSmall("/sys/class/kgsl/kgsl-3d0/gpu_model");
    while(!kgsl.empty() && (kgsl.back()=='\n' || kgsl.back()=='\r'))kgsl.pop_back();
    turnip_choice::Inputs in;
    in.offSwitch=::access((files+"/private-trace/diag-turnip-off").c_str(),F_OK)==0;
    in.onSwitch=::access((files+"/private-trace/diag-turnip").c_str(),F_OK)==0;
    const std::string pref=readSmall(files+"/settings/gpu-driver.txt");
    in.pref=turnip_choice::parsePref(pref.empty()?nullptr:pref.c_str());
    in.bundledPresent=!bundledDir.empty() && ::access((bundledDir+"libvulkan_freedreno.so").c_str(),R_OK)==0;
    in.customPresent=::access((customDir+"libvulkan_freedreno.so").c_str(),R_OK)==0;
    // The guard: a marker left by the last start means it never got past its first seconds.
    const std::string pending=turnipDir+"start-pending.txt";
    const std::string left=readSmall(pending);
    if(!left.empty()){
        writeSmall(turnipDir+"failed.txt",left.c_str());::unlink(pending.c_str());
        __android_log_print(ANDROID_LOG_WARN,"RecompPrivateTrace","TURNIP_GUARD last-start-failed source=%s",left.c_str());
    }
    const std::string failed=readSmall(turnipDir+"failed.txt");
    in.failedLast=turnip_choice::parseSource(failed.empty()?nullptr:failed.c_str());
    in.a722=turnip_choice::adreno722(deviceId,gpuName.c_str(),kgsl.c_str(),soc);
    in.a730=turnip_choice::adreno730(soc,platform);
    const turnip_choice::Choice choice=turnip_choice::decide(in);
    __android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace",
        "TURNIP_CHOICE driver=%s source=%s reason=%s soc=%s platform=%s gpu_id=%u gpu=%s kgsl=%s bundled=%d custom=%d",
        choice.turnip?"turnip":"system",turnip_choice::word(choice.source),choice.reason,soc[0]?soc:"-",platform[0]?platform:"-",
        deviceId,gpuName.empty()?"-":gpuName.c_str(),kgsl.empty()?"-":kgsl.c_str(),int(in.bundledPresent),int(in.customPresent));
    // What the launcher shows on the Graphics driver row (TurnipDriver.LAST): the driver this start used, and why.
    {
        char last[160];std::snprintf(last,sizeof last,"%s %s %s\n",choice.turnip?"turnip":"system",turnip_choice::word(choice.source),
            choice.reason);
        ::mkdir(turnipDir.c_str(),0700);writeSmall(turnipDir+"last-start.txt",last);
        if(choice.turnip)turnipLastStart=turnipDir+"last-start.txt";
    }
    if(!choice.turnip)return nullptr;
    void* probe=dlopen("libturnip_probe.so",RTLD_NOW|RTLD_LOCAL);
    if(!probe){const char* why=dlerror();
        __android_log_print(ANDROID_LOG_WARN,"RecompPrivateTrace","TURNIP_OPEN result=no-probe-library %s",why?why:"-");return nullptr;}
    const auto open=reinterpret_cast<void*(*)(const char*,const char*)>(dlsym(probe,"recomp_turnip_open_v2"));
    if(!open){__android_log_print(ANDROID_LOG_WARN,"RecompPrivateTrace","TURNIP_OPEN result=no-open-entry");return nullptr;}
    if(writeSmall(pending,turnip_choice::word(choice.source))){
        turnipPending=pending;
        try{std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(45));turnipStarted();}).detach();}catch(...){}
    }
    return open(files.c_str(),(choice.source==turnip_choice::Source::Custom?customDir:bundledDir).c_str());
}
void turnipHandOff(void* library,void* handle){
    if(!handle){ // chosen but not opened (no driver file, the probe library refused): the system driver runs
        if(!turnipLastStart.empty())writeSmall(turnipLastStart,"system none driver-not-opened\n");
        turnipStarted();return;
    }
    const auto take=reinterpret_cast<int(*)(void*)>(dlsym(library,"recomp_vk_loader_v1"));
    const int taken=take?take(handle):-1;
    __android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace","TURNIP_HANDOFF result=%s",taken==1?"taken":taken==0?"too-late":"no-hook-in-library");
    // Fork: a game library without the hook (or one that took it too late) runs on the system driver; the Graphics driver row says so.
    if(taken!=1 && !turnipLastStart.empty()){
        writeSmall(turnipLastStart,taken==0?"system none hook-too-late\n":"system none game-code-has-no-driver-hook\n");
        turnipStarted();
    }
}
#endif
std::atomic_flag prepared=ATOMIC_FLAG_INIT;
std::atomic_flag checked=ATOMIC_FLAG_INIT;
constexpr char LibraryName[]="private-trace-library.so";
constexpr char WindowLibraryName[]="private-trace-window.so";
constexpr char LiveLibraryName[]="private-trace-live.so";
const char* libraryName(int mode){return mode>=3?LiveLibraryName:(mode==2?WindowLibraryName:LibraryName);}
PrivateFrameSurface frameSurface;
recomp::input::GamepadSnapshot gamepad;
std::atomic_flag reportedInputRead=ATOMIC_FLAG_INIT;
std::atomic<int> reportedLatched{0}; // 2026-11-09: bounded INPUT_LATCH lines (the press latch delivered a tap)
std::atomic_uint32_t lastReportedInputPacket{0};
std::atomic_uint32_t reportedInputPackets{0};
// qol-touch (touch-controls-spec SPEC 1.3): the library's control-context export, looked up once the game library is loaded (null: an
// older library, no context touch layouts).
std::atomic<int(*)()> touchContext{nullptr};
// side-menu (trainer page): the library's trainer API (local-analysis/trainer-mods/src/trainer_glue.inc), null when the build has none
std::atomic<int(*)(int,int,int,int)> trainerRequest{nullptr};std::atomic<unsigned(*)()> trainerState{nullptr};
std::atomic<int(*)(int)> imenuOp{nullptr};std::atomic<int(*)(int)> aimAssistOp{nullptr};std::atomic<int(*)(float,float)> cameraTurnOp{nullptr}; // (+ Update 1 touch: recomp_camera_turn_v1) // (+ Update 1 touch: recomp_aim_assist_v1) // Update 1: int recomp_imenu_v1(int op) (ALLOCATION: Quick Menu Style); null without it
std::atomic<int(*)(char*,int)> trainerStatus{nullptr};std::atomic<int(*)(char*,int)> modsStatus{nullptr};std::atomic<int(*)(char*,int)> modsStatusV2{nullptr};std::atomic<int(*)(int,int,char*,int)> trainerList{nullptr};
std::atomic<int(*)(float*,int)> fpsRead{nullptr}; // (v714: recomp_fps_v1)
std::atomic<int(*)()> phoneState{nullptr}; // (v717: recomp_phone_state_v1, SPEC 3.15)
std::atomic<int(*)(int)> myMusicReport{nullptr};std::atomic<int(*)()> myMusicState{nullptr}; // (Update 1 P6: recomp_my_music_v1 / _state_v1)

// Update 1 (Sandbox): the launcher's play mode (PlayMode.nativeValue: -1 none named, 0 Story, 1 Sandbox), set once by the activity
// before the runner starts; and the gate's refusal (play_mode_gate.h; 0 = none), read by the activity when runTrace gave nothing.
std::atomic<int> requestedPlayMode{-1};std::atomic<int> playModeRefused{0};

bool limit(int resource,rlim_t amount){
    const struct rlimit wanted{amount,amount};struct rlimit observed{};
    return !setrlimit(resource,&wanted) && !getrlimit(resource,&observed) &&
        observed.rlim_cur==amount && observed.rlim_max==amount;
}

bool privateProcess(){
    // 2026-11-24 (lead): the app's own package, from the loader's install path (private_process.h), so a test id works too; the
    // edition's fixed name when that path has another shape (as before). Logged once.
    static const std::string expected=[]{
        Dl_info info{};
        const std::string path=dladdr(reinterpret_cast<void*>(&privateProcess),&info) && info.dli_fname?info.dli_fname:"";
        const std::string package=recomp::private_process::packageFromLibraryPath(path);
        const std::string name=recomp::private_process::expectedProcess(package,"dev.recompbootstrap.smoke.qol:private_trace");
        __android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace","PRIVATE_PROCESS expected=%s source=%s",name.c_str(),package.empty()?"fixed":"package");
        return name;
    }();
    char name[128]{};
    const int fd=open("/proc/self/cmdline",O_RDONLY|O_CLOEXEC);
    if(fd<0)return false;
    const ssize_t bytes=read(fd,name,sizeof(name)-1);close(fd);
    return bytes>0 && expected==name;
}

bool libraryFile(int fd){
    struct stat info{};
    unsigned char header[64]{};
    if(fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_uid!=geteuid() ||
        (info.st_mode&0777)!=0400 || info.st_nlink!=1 || info.st_size<64 ||
        info.st_size>512LL*1024*1024 || pread(fd,header,sizeof(header),0)!=sizeof(header))return false;
    constexpr unsigned char elf[]{0x7f,'E','L','F',2,1,1};
    constexpr unsigned char machine[]{3,0,0xb7,0};
    constexpr unsigned char entry[8]{};
    return !std::memcmp(header,elf,sizeof(elf)) && !std::memcmp(header+16,machine,4) &&
        !std::memcmp(header+24,entry,8);
}

std::string directoryString(JNIEnv* env,jstring directory){
    if(!directory || env->GetStringUTFLength(directory)>4000)return {};
    const char* value=env->GetStringUTFChars(directory,nullptr);
    if(!value)return {};
    std::string result(value);env->ReleaseStringUTFChars(directory,value);
    if(result.empty() || result[0]!='/')return {};
    return result;
}

int ownedDirectory(const std::string& path){
    const int parent=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(parent<0)return -1;
    struct stat info{};
    // Android files/ is771 with the app's own group. Do not chmod it.
    if(fstat(parent,&info) || !S_ISDIR(info.st_mode) || info.st_uid!=geteuid() ||
        info.st_gid!=getegid() || (info.st_mode&0002)){close(parent);return -1;}
    const int child=openat(parent,"private-trace",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);close(parent);
    if(child<0)return -1;
    if(fstat(child,&info) || info.st_uid!=geteuid() || (info.st_mode&0777)!=0700){close(child);return -1;}
    return child;
}
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_claimRequest(JNIEnv* env,jclass,jstring directory,jstring requestId){
    if(!privateProcess() || !requestId || env->GetStringUTFLength(requestId)!=32)return -1;
    const auto path=directoryString(env,directory);if(path.empty())return -1;
    const char* id=env->GetStringUTFChars(requestId,nullptr);if(!id)return -1;
    char marker[38]="used-";
    bool valid=true;
    for(int i=0;i<32;++i){valid=valid && ((id[i]>='0' && id[i]<='9') || (id[i]>='a' && id[i]<='f'));marker[i+5]=id[i];}
    env->ReleaseStringUTFChars(requestId,id);
    if(!valid)return -1;
    const int parent=ownedDirectory(path);if(parent<0)return -1;
    // Persist admission before any game-library load. Android may recreate a
    // foreground activity after process death: the same request must not rerun.
    const int fd=openat(parent,marker,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0400);
    const int error=errno;close(parent);
    if(fd<0)return error==EEXIST?1:-1;
    return close(fd)==0?0:-1;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_prepareProcess(JNIEnv*,jclass,jboolean traceRun){
    if(!privateProcess() || prepared.test_and_set())return false;
    // The Android framework/driver may attempt optional cache writes while a
    // diagnostic is alive. Exceeding the selected ceiling returns EFBIG instead
    // of SIGXFSZ killing the process. ABI checks permit zero file bytes; explicit
    // game runs permit files up to 256 MiB (2026-09-27: saves; was 64 KiB), never unbounded.
    struct sigaction fileSize{};fileSize.sa_handler=SIG_IGN;sigemptyset(&fileSize.sa_mask);
    if(sigaction(SIGXFSZ,&fileSize,nullptr))return false;
    if(!limit(RLIMIT_CORE,0) || !limit(RLIMIT_FSIZE,traceRun?(rlim_t{1}<<28):0) ||
        !limit(RLIMIT_CPU,traceRun?RLIM_INFINITY:10))return false;
    struct sigaction timeout{};timeout.sa_handler=SIG_DFL;sigemptyset(&timeout.sa_mask);
    if(sigaction(SIGALRM,&timeout,nullptr))return false;
    sigset_t unblocked;sigemptyset(&unblocked);sigaddset(&unblocked,SIGALRM);
    if(sigprocmask(SIG_UNBLOCK,&unblocked,nullptr))return false;
    // Game runs are played interactively: a 1200-CPU-second ceiling ended play
    // after ~8 minutes at ~2.5 cores. Game runs have no CPU or wall ceiling (the
    // host harness stops them); ABI checks keep their 10 CPU-s / 15 s bounds.
    // The installed 2026-09-27 APK carries exactly this as a two-instruction
    // patch (local-analysis/apk-limit-2026-09-27/patch_and_sign.py).
    alarm(traceRun?0:15); // Includes hashing, linker constructors and execution.
    return true;
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_openArguments(JNIEnv* env,jclass,jstring directory,jstring requestId){
    if(!privateProcess() || !requestId || env->GetStringUTFLength(requestId)!=32)return -1;
    const char* id=env->GetStringUTFChars(requestId,nullptr);if(!id)return -1;
    const bool valid=recomp::private_trace::requestId(id);
    char name[37]="run-";if(valid)std::memcpy(name+4,id,32);
    env->ReleaseStringUTFChars(requestId,id);if(!valid)return -1;
    const auto path=directoryString(env,directory);if(path.empty())return -1;
    const int parent=ownedDirectory(path);if(parent<0)return -1;
    const int run=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);close(parent);
    if(run<0)return -1;
    struct stat info{};
    if(fstat(run,&info) || info.st_uid!=geteuid() || (info.st_mode&0777)!=0700){close(run);return -1;}
    const int fd=openat(run,"arguments.bin",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);close(run);
    if(fd<0)return -1;
    if(fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_uid!=geteuid() ||
        (info.st_mode&0777)!=0400 || info.st_nlink!=1 || info.st_size<1 || info.st_size>65536){close(fd);return -1;}
    return fd;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_runTrace(JNIEnv* env,jclass,jint descriptor,
        jstring directory,jstring requestId,jbyteArray manifest,jint frameMode){
    if(frameMode!=0 && frameMode!=2 && frameMode!=3 && frameMode!=4)return nullptr;
    if(!privateProcess() || checked.test_and_set() || !manifest || !requestId)return nullptr;
    const auto path=directoryString(env,directory);
    const auto count=env->GetArrayLength(manifest);
    if(path.empty() || count<1 || count>65536 || env->GetStringUTFLength(requestId)!=32)return nullptr;
    const char* text=env->GetStringUTFChars(requestId,nullptr);if(!text)return nullptr;
    char id[33]{};std::memcpy(id,text,32);env->ReleaseStringUTFChars(requestId,text);
    try {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(count));
        env->GetByteArrayRegion(manifest,0,count,reinterpret_cast<jbyte*>(bytes.data()));
        if(env->ExceptionCheck())return nullptr;
        std::vector<std::string> arguments;
        if(!recomp::private_trace::parseArguments(bytes.data(),bytes.size(),path+"/private-trace",id,arguments))return nullptr;
        std::vector<char*> argv;for(auto& argument:arguments)argv.push_back(argument.data());argv.push_back(nullptr);
        const int fd=fcntl(descriptor,F_DUPFD_CLOEXEC,0);if(fd<0)return nullptr;
        if(!libraryFile(fd)){close(fd);return nullptr;}
        android_dlextinfo extension{};extension.flags=ANDROID_DLEXT_USE_LIBRARY_FD;extension.library_fd=fd;
#if RECOMP_TURNIP
        void* const turnipHandle=turnipOpenChosen(path); // Turnip default-on path (debug builds): before the game library opens
#endif
        void* library=android_dlopen_ext((path+"/private-trace/"+libraryName(frameMode)).c_str(),RTLD_NOW|RTLD_LOCAL,&extension);
#ifdef RECOMP_LOADER_OPEN_LOG
        // The build that is handed out only (CMake option RECOMP_LOADER_OPEN_LOG; the debug build's loader stays the
        // qualified code): the linker's own words when the library is not opened (a refused mapping, an unresolved
        // symbol, a page size the file was not built for). Without them this refusal cannot be told apart from the
        // ones below: the game window shows REJECT NATIVE RUN for all of them, and nobody can look into the app's
        // storage of a build that is not debuggable. The text names files of the app only, never game data.
        if(!library){
            const char* why=dlerror();
            __android_log_print(ANDROID_LOG_ERROR,"RecompPrivateTrace","LIBRARY_OPEN_REFUSED %s: %s",
                libraryName(frameMode),why?why:"the linker gave no reason");
        }else __android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace","LIBRARY_OPENED %s",libraryName(frameMode));
#endif
        close(fd);if(!library)return nullptr;
        using Entry=int (*)(int,char**) noexcept;
#if RECOMP_TURNIP
        if(library)turnipHandOff(library,turnipHandle); // before any entry point; nullptr handle = the system driver, as before
#endif
        const auto entry=reinterpret_cast<Entry>(dlsym(library,"recomp_run_private_trace_v1"));
        const auto entryV2=reinterpret_cast<decltype(&recomp_run_private_trace_v2)>(dlsym(library,"recomp_run_private_trace_v2"));
        const auto entryV3=reinterpret_cast<decltype(&recomp_run_private_trace_v3)>(dlsym(library,"recomp_run_private_trace_v3"));
        const auto entryV4=reinterpret_cast<decltype(&recomp_run_private_trace_v4)>(dlsym(library,"recomp_run_private_trace_v4"));
        const auto entryV5=reinterpret_cast<decltype(&recomp_run_private_trace_v5)>(dlsym(library,"recomp_run_private_trace_v5"));
        // V6 (attempt v255): V5 plus the window, for libraries that export it (they present only when their own switch is on).
        const auto entryV6=reinterpret_cast<decltype(&recomp_run_private_trace_v6)>(dlsym(library,"recomp_run_private_trace_v6"));
        touchContext.store(reinterpret_cast<int(*)()>(dlsym(library,"recomp_touch_context_v1")),std::memory_order_release); // qol-touch
        trainerRequest.store(reinterpret_cast<int(*)(int,int,int,int)>(dlsym(library,"recomp_trainer_v1")),std::memory_order_release); // side-menu
        imenuOp.store(reinterpret_cast<int(*)(int)>(dlsym(library,"recomp_imenu_v1")),std::memory_order_release); // Update 1 (Quick Menu Style)
        aimAssistOp.store(reinterpret_cast<int(*)(int)>(dlsym(library,"recomp_aim_assist_v1")),std::memory_order_release); // Update 1 touch item 3
        cameraTurnOp.store(reinterpret_cast<int(*)(float,float)>(dlsym(library,"recomp_camera_turn_v1")),std::memory_order_release); // Update 1 touch item 4
        trainerState.store(reinterpret_cast<unsigned(*)()>(dlsym(library,"recomp_trainer_state_v1")),std::memory_order_release);
        trainerStatus.store(reinterpret_cast<int(*)(char*,int)>(dlsym(library,"recomp_trainer_status_v1")),std::memory_order_release);
        trainerList.store(reinterpret_cast<int(*)(int,int,char*,int)>(dlsym(library,"recomp_trainer_list_v1")),std::memory_order_release);
        modsStatus.store(reinterpret_cast<int(*)(char*,int)>(dlsym(library,"recomp_mods_status_v1")),std::memory_order_release);
        modsStatusV2.store(reinterpret_cast<int(*)(char*,int)>(dlsym(library,"recomp_mods_status_v2")),std::memory_order_release); // (Update 1)
        fpsRead.store(reinterpret_cast<int(*)(float*,int)>(dlsym(library,"recomp_fps_v1")),std::memory_order_release);
        phoneState.store(reinterpret_cast<int(*)()>(dlsym(library,"recomp_phone_state_v1")),std::memory_order_release);
        // Update 1 haptics: the rumble exports (rumble.h), handed to the app's haptics thread before the game starts (rumble_port.h);
        // both or neither (a library without them: the thread ends, the game keeps its old answer)
        recomp_rumble_port::port().loaded(reinterpret_cast<recomp_rumble_port::BindFn>(dlsym(library,"recomp_rumble_bind_v1")),
            reinterpret_cast<recomp_rumble_port::WaitFn>(dlsym(library,"recomp_rumble_wait_v1")));
        myMusicReport.store(reinterpret_cast<int(*)(int)>(dlsym(library,"recomp_my_music_v1")),std::memory_order_release); // Update 1 P6
        myMusicState.store(reinterpret_cast<int(*)()>(dlsym(library,"recomp_my_music_state_v1")),std::memory_order_release);
        const bool nativeInput=std::find(arguments.begin(),arguments.end(),"--native-input")!=arguments.end();
#ifdef RECOMP_LOADER_OPEN_LOG
        if((nativeInput && (frameMode!=4 || !entryV5)) ||
            !entry || (frameMode==2 && !entryV2) || (frameMode==3 && !entryV3) || (frameMode==4 && !entryV4)){
            __android_log_print(ANDROID_LOG_ERROR,"RecompPrivateTrace","LIBRARY_ENTRY_MISSING mode=%d v1=%d v2=%d v3=%d v4=%d v5=%d",
                frameMode,entry!=nullptr,entryV2!=nullptr,entryV3!=nullptr,entryV4!=nullptr,entryV5!=nullptr);
        }
#endif
        if(nativeInput && (frameMode!=4 || !entryV5))return nullptr;
        if(!entry || (frameMode==2 && !entryV2) || (frameMode==3 && !entryV3) || (frameMode==4 && !entryV4))return nullptr;
        // Update 1 (Sandbox): the play mode goes to the game code now, before its entry starts the game (and so before any saves
        // state exists); a refusal starts nothing. Once per process; a start that names no mode (a script's) calls nothing.
        {
            int answer=-100;
            const int wanted=requestedPlayMode.load(std::memory_order_acquire);
            const int refused=recomp::play_mode_gate::apply(wanted,reinterpret_cast<int(*)(int)>(dlsym(library,"recomp_play_mode_v1")),&answer);
            if(wanted>=0)__android_log_print(ANDROID_LOG_INFO,"RecompPrivateTrace","PLAY_MODE wanted=%d answer=%d refused=%d",wanted,answer,refused);
            if(refused!=0){playModeRefused.store(refused,std::memory_order_release);return nullptr;}
        }
        // Retain the private library to process death, including guest TLS.
        // Capture only a bounded protocol in memory. Never print it to logcat.
        std::vector<jbyte> protocol(65536+4);std::size_t captured=0;
        int output[2];if(pipe2(output,O_CLOEXEC))return nullptr;
        const int original=fcntl(STDOUT_FILENO,F_DUPFD_CLOEXEC,0);
        const int null=open("/dev/null",O_RDWR|O_CLOEXEC);
        if(original<0 || null<0){close(output[0]);close(output[1]);if(original>=0)close(original);if(null>=0)close(null);return nullptr;}
        std::thread reader;
        try {
            reader=std::thread([&]{
                jbyte buffer[8192];
                for(;;){
                    const ssize_t received=read(output[0],buffer,sizeof(buffer));
                    if(received==0)break;
                    if(received<0){if(errno==EINTR)continue;_exit(125);}
                    if(static_cast<std::size_t>(received)>65536-captured)_exit(126);
                    std::memcpy(protocol.data()+4+captured,buffer,static_cast<std::size_t>(received));
                    captured+=static_cast<std::size_t>(received);
                }
                close(output[0]);
            });
        }catch(...){close(output[0]);close(output[1]);close(original);close(null);return nullptr;}
        std::fflush(stdout);
        if(dup2(output[1],STDOUT_FILENO)<0 || dup2(null,STDERR_FILENO)<0 || dup2(null,STDIN_FILENO)<0)_exit(125);
        close(output[1]);close(null);
        const RecompPrivateTraceCallbacksV2 callbacks{sizeof(RecompPrivateTraceCallbacksV2),2,0,0,nullptr,
            [](void*,const std::uint8_t* rgba,std::uint32_t bytes,std::uint32_t width,std::uint32_t height)noexcept{
                return frameSurface.consume(rgba,bytes,width,height);}};
        const RecompPrivateTraceCallbacksV3 liveCallbacks{sizeof(RecompPrivateTraceCallbacksV3),3,0,0,nullptr,
            [](void*,const std::uint8_t* rgba,std::uint32_t bytes,std::uint32_t width,std::uint32_t height)noexcept{
                return frameSurface.consume(rgba,bytes,width,height,true);}};
        const RecompPrivateTraceCallbacksV4 displayCallbacks{sizeof(RecompPrivateTraceCallbacksV4),4,0,0,nullptr,
            [](void*,std::uint32_t sequence,const std::uint8_t* rgba,std::uint32_t bytes,std::uint32_t width,std::uint32_t height)noexcept{
                return frameSurface.consumeSequenced(sequence,rgba,bytes,width,height);}};
        const RecompPrivateTraceCallbacksV5 inputCallbacks{sizeof(RecompPrivateTraceCallbacksV5),5,0,0,displayCallbacks,nullptr,
            [](void*,std::uint32_t user,recomp::input::GamepadState* state)noexcept{
                if(!state)return -1;
                const int connected=gamepad.read(user,*state);
                if(connected){const auto latched=gamepad.lastLatched();if(latched && reportedLatched.fetch_add(1)<64)
                    __android_log_print(ANDROID_LOG_INFO,"RecompNativeInput","INPUT_LATCH delivered buttons=%04x packet=%u",latched,state->packet);}
                if(connected && !reportedInputRead.test_and_set())
                    __android_log_print(ANDROID_LOG_INFO,"RecompNativeInput","guest queried actual connected controller packet=%u",state->packet);
                // Bounded evidence of what the guest actually sampled, distinct
                // from Android key delivery. Never log every polling call.
                if(connected && lastReportedInputPacket.exchange(state->packet)!=state->packet &&
                   reportedInputPackets.fetch_add(1)<128)
                    __android_log_print(ANDROID_LOG_INFO,"RecompNativeInput",
                        "GUEST_SAMPLE packet=%u buttons=%04x LT=%u RT=%u LX=%d LY=%d RX=%d RY=%d",
                        state->packet,state->buttons,state->leftTrigger,state->rightTrigger,
                        state->leftX,state->leftY,state->rightX,state->rightY);
                return connected;
            },[](void*,std::uint32_t user,recomp::input::GamepadState* state)noexcept{
                return state?gamepad.readCapabilities(user,*state):-1;
            }};
        const RecompPrivateTraceCallbacksV6 windowCallbacks{sizeof(RecompPrivateTraceCallbacksV6),6,0,0,inputCallbacks,nullptr,
            [](void*,std::uint64_t* generation)noexcept{return frameSurface.acquireForLibrary(generation);},
            [](void*,ANativeWindow* window)noexcept{PrivateFrameSurface::releaseForLibrary(window);},
            [](void*)noexcept{return frameSurface.windowGeneration();}};
        const int result=nativeInput && entryV6?entryV6(static_cast<int>(arguments.size()),argv.data(),&windowCallbacks):
            nativeInput?entryV5(static_cast<int>(arguments.size()),argv.data(),&inputCallbacks):
            (frameMode==4?entryV4(static_cast<int>(arguments.size()),argv.data(),&displayCallbacks):
            (frameMode==3?entryV3(static_cast<int>(arguments.size()),argv.data(),&liveCallbacks):
            (frameMode==2?entryV2(static_cast<int>(arguments.size()),argv.data(),&callbacks):
                entry(static_cast<int>(arguments.size()),argv.data()))));
#if RECOMP_TURNIP
        turnipStarted(); // the game ran and returned: the driver did not stop its start
#endif
        std::fflush(stdout);
        if(dup2(original,STDOUT_FILENO)<0)_exit(125);
        close(original);reader.join();
        // Small binary envelope: big-endian return code, then raw private protocol.
        for(int i=0;i<4;++i)protocol[static_cast<std::size_t>(i)]=static_cast<jbyte>(static_cast<unsigned>(result)>>(24-i*8));
        const auto length=static_cast<jsize>(captured+4);
        jbyteArray reply=env->NewByteArray(length);if(!reply)return nullptr;
        env->SetByteArrayRegion(reply,0,length,protocol.data());return reply;
    } catch(...) {return nullptr;}
}

extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_updateGamepad(JNIEnv*,jclass,jboolean connected,
        jint buttons,jint leftTrigger,jint rightTrigger,jint leftX,jint leftY,jint rightX,jint rightY){
    const auto axis=[](int value){return static_cast<std::int16_t>(std::clamp(value,-32768,32767));};
    recomp::input::GamepadState state;
    // qol-touch (2026-10-24, as the Thor edition's thor-maptap): 0x0800 (reserved in XINPUT_GAMEPAD; the mapper never sets it) passes:
    // QolGesture's map-tap request to the library (map_tap.h), which removes it before the game reads the pad. Capabilities below keep it out.
    state.buttons=static_cast<std::uint16_t>(buttons&0xFFFF);
    state.leftTrigger=static_cast<std::uint8_t>(std::clamp(leftTrigger,0,255));
    state.rightTrigger=static_cast<std::uint8_t>(std::clamp(rightTrigger,0,255));
    state.leftX=axis(leftX);state.leftY=axis(leftY);state.rightX=axis(rightX);state.rightY=axis(rightY);
    gamepad.publish(connected,state);
}

extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_setGamepadLatch(JNIEnv*,jclass,jboolean on){
    gamepad.latchPresses(on==JNI_TRUE);
    __android_log_print(ANDROID_LOG_INFO,"RecompNativeInput","INPUT_LATCH on=%d",on==JNI_TRUE?1:0);
}

extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_updateGamepadCapabilities(JNIEnv*,jclass,jint buttons,jint axes,jint triggers){
    recomp::input::GamepadState state;state.buttons=static_cast<std::uint16_t>(buttons&0xF7FF);
    state.leftX=(axes&1)?32767:0;state.leftY=(axes&2)?32767:0;
    state.rightX=(axes&4)?32767:0;state.rightY=(axes&8)?32767:0;
    state.leftTrigger=(triggers&1)?255:0;state.rightTrigger=(triggers&2)?255:0;
    gamepad.capabilities(state);
}

// qol-touch: the player's control context (touch_context.h word: context | (vehicleType+1) << 8, bit 15 = the pause full map); -2 when the
// library has no export, -1 before its guest memory exists. A few relaxed loads in the library; no lock, no guest code.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_readTouchContext(JNIEnv*,jclass){
    const auto f=touchContext.load(std::memory_order_acquire);
    return f?f():-2;
}

// side-menu: the trainer (recomp_trainer_v1 and friends). -100 when the build has no trainer (or the library is not loaded yet).
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_trainerRequest(JNIEnv*,jclass,jint action,jint a0,jint a1,jint a2){
    const auto f=trainerRequest.load(std::memory_order_acquire);return f?f(action,a0,a1,a2):-100;
}
// Update 1 touch item 4: int recomp_camera_turn_v1(dYaw, dPitch) (ALLOCATION section 14): 0 accepted, 1 refused; -100 without the export.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_cameraTurn(JNIEnv*,jclass,jfloat dYaw,jfloat dPitch){
    const auto f=cameraTurnOp.load(std::memory_order_acquire);return f?f(dYaw,dPitch):-100;
}
// Update 1 touch item 3: recomp_aim_assist_v1(mode); -100 without the export.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_aimAssist(JNIEnv*,jclass,jint mode){
    const auto f=aimAssistOp.load(std::memory_order_acquire);return f?f(mode):-100;
}
// Update 1 (Quick Menu Style): recomp_imenu_v1(op); -100 when the library has no such export (or is not loaded yet).
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_imenu(JNIEnv*,jclass,jint op){
    const auto f=imenuOp.load(std::memory_order_acquire);return f?f(op):-100;
}
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_trainerState(JNIEnv*,jclass){
    const auto f=trainerState.load(std::memory_order_acquire);return f?jint(f()):-100;
}
extern "C" JNIEXPORT jstring JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_trainerStatus(JNIEnv* env,jclass){
    const auto f=trainerStatus.load(std::memory_order_acquire);if(!f)return nullptr;
    char b[160]{};f(b,int(sizeof b));b[sizeof b-1]=0;return env->NewStringUTF(b);
}
// Update 1 haptics (Haptics.java): recomp_rumble_bind_v1 (-100 before the library is open or without the export) and
// recomp_rumble_wait_v1 (>= 0: seq << 32 | packed; -1 no change in time, -2 no rumble in this library, -3 not open yet). The wait
// blocks the haptics thread (never the main thread) until the game changes its motor value.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_Haptics_rumbleBind(JNIEnv*,jclass,jint on){return recomp_rumble_port::port().bind(on);}
extern "C" JNIEXPORT jlong JNICALL
Java_dev_recompbootstrap_smoke_Haptics_rumbleWait(JNIEnv*,jclass,jint lastSeq,jint timeoutMs){
    return static_cast<jlong>(recomp_rumble_port::port().waitChange(static_cast<unsigned>(lastSeq),timeoutMs));
}

// v714: the frame-rate counter's rates for the app's label (recomp_fps_v1); -100 without the export (the library then draws its own).
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_readFps(JNIEnv* env,jclass,jfloatArray out){
    const auto f=fpsRead.load(std::memory_order_acquire);if(!f)return -100;
    float v[3]{};const int on=f(v,3);
    if(out && env->GetArrayLength(out)>=3)env->SetFloatArrayRegion(out,0,3,v);
    return on;
}
// v717: the phone pad's signal (recomp_phone_state_v1: bit 0 the game's phone is up); -100 without the export (SPEC 3.15).
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_phoneState(JNIEnv*,jclass){
    const auto f=phoneState.load(std::memory_order_acquire);return f?f():-100;
}
// Update 1 P6 My Music (my_music.h): the app's player state to the game (recomp_my_music_v1) and the game's state word for the
// player (recomp_my_music_state_v1). -100 without the exports. One atomic store / a few relaxed loads in the library; no lock.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_myMusicReport(JNIEnv*,jclass,jint state){
    const auto f=myMusicReport.load(std::memory_order_acquire);return f?f(state):-100;
}
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_myMusicState(JNIEnv*,jclass){
    const auto f=myMusicState.load(std::memory_order_acquire);return f?f():-100;
}
// script-mods: the library's mods line (recomp_mods_status_v1); null without the export.
extern "C" JNIEXPORT jstring JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_modsStatus(JNIEnv* env,jclass){
    // Update 1 (Mods page): the v2 status when the library has it: one line per mod, pure ASCII by construction (script_mods.h
    // encodeName), so NewStringUTF is safe; first line = v1's words. Called from the side menu only, never per frame.
    if(const auto f2=modsStatusV2.load(std::memory_order_acquire)){
        static std::mutex m;std::lock_guard<std::mutex> l(m);static std::vector<char> b(64*1024);
        f2(b.data(),int(b.size()));b.back()=0;return env->NewStringUTF(b.data());
    }
    const auto f=modsStatus.load(std::memory_order_acquire);if(!f)return nullptr;
    char b[512]{};f(b,int(sizeof b));b[sizeof b-1]=0;return env->NewStringUTF(b);
}
// The list's size; the label of `index` (when in range) into out[0]. -100 without the export.
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_trainerList(JNIEnv* env,jclass,jint list,jint index,jobjectArray out){
    const auto f=trainerList.load(std::memory_order_acquire);if(!f)return -100;
    char b[96]{};const int n=f(list,index,b,int(sizeof b));b[sizeof b-1]=0;
    if(out && env->GetArrayLength(out)>0 && index>=0 && index<n)env->SetObjectArrayElement(out,0,env->NewStringUTF(b));
    return n;
}

extern "C" JNIEXPORT jintArray JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_readGamepadForDiagnostics(JNIEnv* env,jclass){
    recomp::input::GamepadState state;
    const jint connected=gamepad.read(0,state);
    const jint values[]{connected,static_cast<jint>(state.packet),state.buttons,state.leftTrigger,state.rightTrigger,
            state.leftX,state.leftY,state.rightX,state.rightY};
    jintArray result=env->NewIntArray(9);
    if(result)env->SetIntArrayRegion(result,0,9,values);
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_openLibrary(JNIEnv* env,jclass,jstring directory,jint frameMode){
    if(!privateProcess() || (frameMode!=0 && frameMode!=2 && frameMode!=3 && frameMode!=4))return -1;
    const auto path=directoryString(env,directory);if(path.empty())return -2;
    const int child=ownedDirectory(path);
    if(child<0)return -7;
    const int fd=openat(child,libraryName(frameMode),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);close(child);
    if(fd<0)return -5;
    if(!libraryFile(fd)){close(fd);return -6;}
    return fd;
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_checkAbi(JNIEnv* env,jclass,jint descriptor,jstring directory){
    if(!privateProcess() || checked.test_and_set())return 1;
    const auto path=directoryString(env,directory);if(path.empty())return 2;
    const int fd=fcntl(descriptor,F_DUPFD_CLOEXEC,0);
    if(fd<0)return 3;
    if(!libraryFile(fd)){close(fd);return 4;}
    android_dlextinfo extension{};extension.flags=ANDROID_DLEXT_USE_LIBRARY_FD;extension.library_fd=fd;
    void* library=android_dlopen_ext((path+"/private-trace/"+LibraryName).c_str(),RTLD_NOW|RTLD_LOCAL,&extension);
    close(fd);
    if(!library)return 5;
    // Intentionally retain the library for the rest of this dedicated process.
    // No unload/reload is supported, including after rejected ABI behavior.
    using Entry=int (*)(int,char**) noexcept;
    const auto entry=reinterpret_cast<Entry>(dlsym(library,"recomp_run_private_trace_v1"));
    if(!entry || dlsym(library,"main") || dlsym(library,"_xstart"))return 6;
    char name[]="/private-abi-fixture";char* valid[]{name,nullptr};char* nullString[]{nullptr};
    char longArgument[4098];std::memset(longArgument,'x',sizeof(longArgument));longArgument[4097]=0;
    char* invalid[]{longArgument,nullptr};
    if(entry(0,nullptr)!=2 || entry(-1,valid)!=2 || entry(1025,valid)!=2 ||
        entry(1,nullptr)!=2 || entry(1,nullString)!=2 || entry(1,invalid)!=2)return 7;
    int first=-1,second=-1;
    try {
        std::thread one([&]{first=entry(1,valid);});
        try {std::thread two([&]{second=entry(1,valid);});two.join();}
        catch(...){one.join();return 8;}
        one.join();
    } catch(...){return 8;}
    if(!((first==2 && second==3) || (first==3 && second==2)) || entry(1,valid)!=3)return 9;
    return 0;
}

extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_finishCheck(JNIEnv*,jclass){
    if(privateProcess())alarm(0);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_attachFrameSurface(JNIEnv* env,jclass,jobject surface,jint width,jint height,jboolean reject,jboolean failAfterPresent,jboolean rejectSecond){
    if(!privateProcess() || !surface)return false;
    return frameSurface.attach(ANativeWindow_fromSurface(env,surface),width,height,reject,failAfterPresent,rejectSecond);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_resizeFrameSurface(JNIEnv*,jclass,jint width,jint height){
    if(privateProcess())frameSurface.resize(width,height);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_detachFrameSurface(JNIEnv*,jclass){
    if(privateProcess())frameSurface.detach();
}

// Update 1 (Sandbox): the play mode for runTrace (PrivateTraceActivity.onCreate, before the runner), and the gate's refusal.
extern "C" JNIEXPORT void JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_setPlayMode(JNIEnv*,jclass,jint mode){
    requestedPlayMode.store(mode,std::memory_order_release);
}
extern "C" JNIEXPORT jint JNICALL
Java_dev_recompbootstrap_smoke_PrivateTraceActivity_playModeRefusal(JNIEnv*,jclass){
    return playModeRefused.load(std::memory_order_acquire);
}
