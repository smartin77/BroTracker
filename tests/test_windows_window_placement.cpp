#include "test_framework.h"
#include "temporary_directory.h"
#include "ui/windows/window_placement.h"
#include <fstream>
#include <process.h>
using namespace BroTracker;
TEST_CASE(WindowPlacementRestoresIdentityAndRelativePositionIncludingNegativeDesktop) {
    std::vector<WindowWorkArea> displays{{"primary",0,0,1920,1032},{"second",1920,0,1920,1032}};
    WindowPlacementRecord r{"second",280,150};int x=17,y=19;
    CHECK(ResolveWindowPlacement(r,displays,646,509,x,y));CHECK_EQ(x,2200);CHECK_EQ(y,150);
    // Same physical monitor moved left/above primary: identity, not display index.
    displays={{"second",-1920,-1080,1920,1032},{"primary",0,0,1920,1032}};
    CHECK(ResolveWindowPlacement(r,displays,646,509,x,y));CHECK_EQ(x,-1640);CHECK_EQ(y,-930);
    WindowPlacementRecord captured;
    CHECK(RememberWindowPlacement(captured,true,displays[0],x,y,646,509));
    CHECK_EQ(captured.identity,r.identity);CHECK_EQ(captured.dx,r.dx);CHECK_EQ(captured.dy,r.dy);
}
TEST_CASE(WindowPlacementFallbackNeverChangesDefaultCoordinates) {
    const std::vector<WindowWorkArea> displays{{"primary",0,40,1920,992}};
    for(const WindowPlacementRecord r: {WindowPlacementRecord{"missing",20,20},
        {"primary",-1,20},{"primary",20,-1},{"primary",1500,20},{"primary",20,700},
        {"primary",INT64_MAX,0},{"",0,0}}) {
        int x=123,y=456;CHECK(!ResolveWindowPlacement(r,displays,646,509,x,y));CHECK_EQ(x,123);CHECK_EQ(y,456);
    }
    int x=1,y=2;
    CHECK(!ResolveWindowPlacement({"primary",0,0},{{"primary",0,0,320,240}},646,509,x,y));
    CHECK(!ResolveWindowPlacement({"primary",280,0},{{"primary",INT32_MAX-100,0,1920,1032}},646,509,x,y));
    CHECK(!ResolveWindowPlacement({"primary",0,0},{{"primary",0,0,1920,1080},{"primary",1920,0,1920,1080}},646,509,x,y));
    CHECK(ResolveWindowPlacement({"primary",1274,483},displays,646,509,x,y));CHECK_EQ(y,523);
}
TEST_CASE(WindowPlacementIgnoresMinimizedMaximizedAndFullscreenGeometry) {
    WindowPlacementRecord r{"second",20,30};
    for(const auto point:{-32000,0,1920}) {
        CHECK(!RememberWindowPlacement(r,false,{"primary",0,0,1920,1032},point,point,646,509));
        CHECK_EQ(r.identity,"second");CHECK_EQ(r.dx,20);CHECK_EQ(r.dy,30);
    }
}
TEST_CASE(WindowPlacementKeepsLastRestorablePositionWhenWindowMovesPastWorkArea) {
    const WindowWorkArea monitor{"second",1920,40,1920,992};
    WindowPlacementRecord r;
    CHECK(RememberWindowPlacement(r,true,monitor,2180,140,646,509));
    CHECK(!RememberWindowPlacement(r,true,monitor,1919,140,646,509));
    CHECK(!RememberWindowPlacement(r,true,monitor,3195,140,646,509));
    CHECK(!RememberWindowPlacement(r,true,monitor,2180,524,646,509));
    int x=0,y=0;
    CHECK(ResolveWindowPlacement(r,{monitor},646,509,x,y));
    CHECK_EQ(x,2180);CHECK_EQ(y,140);
}
TEST_CASE(WindowPlacementCodecAndPreferenceReplacement) {
    const WindowPlacementRecord r{"interface:\\?\\display#monitor",280,150};WindowPlacementRecord out;
    CHECK(DecodeWindowPlacement(EncodeWindowPlacement(r),out));CHECK_EQ(out.identity,r.identity);CHECK_EQ(out.dx,280);
    for(const std::string text:{"", "BTXWINDOW2 \"x\" 0 0", "BTXWINDOW1 \"x\" 0", "BTXWINDOW1 \"x\" 0 0 extra",
        "BTXWINDOW1 \"x\" 999999999999999999999999999 0", "BTXWINDOW1 \"x\" 1000001 0", "BTXWINDOW1 \"\" 0 0", "BTXWINDOW1 \"x\" 1.5 0"}) {
        CHECK(!DecodeWindowPlacement(text,out));CHECK_EQ(out.identity,r.identity);CHECK_EQ(out.dx,280);
    }
    TemporaryTestDirectory temp;const auto path=temp.Path()/"windows-window.state";
    CHECK(!ReadWindowPlacement(path,out));CHECK(WriteWindowPlacement(path,r));CHECK(ReadWindowPlacement(path,out));CHECK_EQ(out.identity,r.identity);
    CHECK(WriteWindowPlacement(path,{"second",-10,20}));CHECK(ReadWindowPlacement(path,out));CHECK_EQ(out.identity,"second");CHECK_EQ(out.dx,-10);
    CHECK(!WriteWindowPlacement(path,{"",0,0}));CHECK(ReadWindowPlacement(path,out));CHECK_EQ(out.identity,"second");
    // Unowned/stale temporary evidence must neither be overwritten nor deleted.
    auto collision=path; // Windows update uses a process-scoped, exclusively created sibling.
    // Find its PID without importing Windows macro names into the policy tests.
    collision += "."+std::to_string(_getpid())+".tmp";
    {std::ofstream file(collision);file<<"unrelated temporary evidence";}
    CHECK(!WriteWindowPlacement(path,r));CHECK(ReadWindowPlacement(path,out));CHECK_EQ(out.identity,"second");
    CHECK(std::filesystem::exists(collision));
    CHECK(!WriteWindowPlacement(temp.Path()/"missing"/"state",r));
    {std::ofstream file(path);file<<"corrupt";}
    CHECK(!ReadWindowPlacement(path,out));CHECK_EQ(out.identity,"second");
}
TEST_CASE(WindowPlacementSafeConfigDoesNotCreatePreferencesOrInitializeVideo) {
    TemporaryTestDirectory temp;const auto path=temp.Path()/"windows-window.state";
    WindowsWindowPlacement disabled(path,nullptr,false);
    disabled.BeforeShow(nullptr);disabled.Observe(nullptr);disabled.Save();
    CHECK(!std::filesystem::exists(path));
}
