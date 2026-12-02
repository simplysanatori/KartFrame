// The desktop window in VR (vr/standalone_headset.h): never shown on the Frame, shown on PC,
// always shown without VR, and KARTFRAME_DESKTOP_WINDOW picks one for a test or an A/B.
#include "vr/standalone_headset.h"
#include <iostream>
using namespace mkw::vr;
int main() {
    int failures=0;
    const auto check=[&](bool result,const char* message) { if(!result) { ++failures;std::cerr<<message<<'\n'; } };
    check(ChooseDesktopWindowInVr(true,true,nullptr)==DesktopWindowInVr::Hidden,"Frame in VR: the window is never shown");
    check(ChooseDesktopWindowInVr(true,false,nullptr)==DesktopWindowInVr::Shown,"PC VR: the window shows as before");
    check(ChooseDesktopWindowInVr(false,true,nullptr)==DesktopWindowInVr::Shown,"Frame without VR: the window shows");
    check(ChooseDesktopWindowInVr(false,true,"hidden")==DesktopWindowInVr::Shown,"without VR the switch cannot hide the window");
    check(ChooseDesktopWindowInVr(true,true,"")==DesktopWindowInVr::Hidden,"an empty switch is the default");
    check(ChooseDesktopWindowInVr(true,true,"shown")==DesktopWindowInVr::Shown,"shown brings the window back on the Frame");
    check(ChooseDesktopWindowInVr(true,true,"1")==DesktopWindowInVr::Shown,"1 is shown");
    check(ChooseDesktopWindowInVr(true,false,"hidden")==DesktopWindowInVr::Hidden,"hidden on PC (the desktop check of the Frame path)");
    check(ChooseDesktopWindowInVr(true,false,"0")==DesktopWindowInVr::Hidden,"0 is hidden");
    check(ChooseDesktopWindowInVr(true,true,"clear")==DesktopWindowInVr::Clear,"clear maps it see-through");
    check(ChooseDesktopWindowInVr(true,true,"bogus")==DesktopWindowInVr::Hidden,"an unknown value is the default");
#if defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
    check(KF_STANDALONE_HEADSET==1,"Linux Arm64 is the standalone headset");
#else
    check(KF_STANDALONE_HEADSET==0,"this platform is not a standalone headset");
#endif
    std::cout<<(failures?"FAIL":"PASS")<<": desktop window\n";
    return failures?1:0;
}
