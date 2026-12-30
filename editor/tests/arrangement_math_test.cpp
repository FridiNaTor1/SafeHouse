// Standalone C++17 with Libraries/include on the include path. No game data.
#include "../game/editor_arrangement_math.h"

#include <cstdio>
#include <limits>

namespace
{
using namespace edimpl::arranging;
int failures=0;
void Check(bool ok,const char* message)
{
    if (!ok) { std::fprintf(stderr,"FAIL %s\n",message); ++failures; }
}
bool Near(Point a,Point b) { return glm::length(a-b)<1e-8; }

void Spacing()
{
    const Points positions={{-412.7,-5110.7,369.7},{406.5,1118.6,369.7},{406.5,-2909.5,369.7}};
    Points shift;
    const Point y{0,1,0};
    Check(Plan(positions,2,y,Layout::Spacing,175,shift)==Result::Ready,"three selected origins");
    Check(Near(positions[0]+shift[0],{-412.7,-3084.5,369.7}),"negative side");
    Check(Near(positions[1]+shift[1],{406.5,-2734.5,369.7}),"positive side");
    Check(Near(shift[2],Point(0.0)),"middle primary remains fixed");
    Points moved=positions;
    for (std::size_t i=0;i<moved.size();++i) moved[i]+=shift[i];
    Point span;
    Check(Measure(moved,glm::dmat3(1.),span) && Near(span,{819.2,350,0}),"world span in cm");
    Check(Plan(moved,2,y,Layout::Spacing,175,shift)==Result::Ready &&
          Near(shift[0],Point(0.)) && Near(shift[1],Point(0.)),"idempotent spacing");
    Check(Plan(positions,0,y,Layout::Distribute,0,shift)==Result::Ready &&
          Near(shift[0],Point(0.)) && Near(shift[1],Point(0.)) &&
          Near(positions[2]+shift[2],{406.5,-1996.05,369.7}),"unsorted endpoints stay fixed");
    const Points coincident(3,Point(42.0));
    Check(Plan(coincident,1,y,Layout::Spacing,80,shift)==Result::Ready &&
          Near(shift[0],-80.*y) && Near(shift[1],Point(0.)) && Near(shift[2],80.*y),"stable coincident order");
    const auto previous=shift;
    Check(Plan(coincident,1,y,Layout::Distribute,0,shift)==Result::NoSpan && shift==previous,"invalid span is atomic");
    Check(Plan(positions,1,y,Layout::Spacing,0,shift)==Result::Invalid && shift==previous,"zero step");
    Check(Plan(positions,3,y,Layout::Align,0,shift)==Result::Invalid && shift==previous,"missing primary");
    Check(Plan(positions,1,y,Layout::Spacing,std::numeric_limits<double>::infinity(),shift)==Result::Invalid &&
          shift==previous,"invalid step");
}

void LocalAxes()
{
    const Points origins={{5,8,2},{2,2,7}};
    const Point axis{3,4,0};
    Points shift;
    Check(Plan(origins,1,axis,Layout::Align,0,shift)==Result::Ready &&
          Near(shift[0],{-3.96,-5.28,0}) && Near(shift[1],Point(0.)),"local projection");
    Check(Plan(origins,1,-axis,Layout::Spacing,25,shift)==Result::Ready &&
          Near(shift[0],{11.04,14.72,0}),"negative scale, spacing in cm");
    glm::dmat3 parent(1.), stored(1.);
    parent[0]={0,-2,0}; parent[1]={3,0,0}; parent[2]={0,0,-4};
    stored[0]={2,0,0}; stored[1]={0,.5,0};
    Point delta{6,-4,8};
    Check(StoredDelta(false,stored,parent*stored,delta) && Near(delta,{2,2,-2}),"parent rotation and scale");
    delta={6,-4,8};
    Check(StoredDelta(true,stored,parent*stored,delta) && Near(delta,{6,-4,8}),"proxy uses world displacement");
    Check(!StoredDelta(false,stored,glm::dmat3(0.),delta),"singular parent");
    Check(Plan(origins,0,Point(0.),Layout::Align,0,shift)==Result::Invalid,"zero axis");
    auto invalid=origins;
    invalid[1].z=std::numeric_limits<double>::quiet_NaN();
    Check(Plan(invalid,0,axis,Layout::Align,0,shift)==Result::Invalid,"non-finite origin");
}

void Floors()
{
    const Points origins={{10,2,160},{30,-8,120}};
    Points shift;
    std::size_t failed=99;
    auto slope=[](Point p,double& z){ z=2.*p.x; return true; };
    Check(Floor(origins,15.,slope,shift,failed)==Result::Ready &&
          Near(shift[0],{0,0,-125}) && Near(shift[1],{0,0,-45}),"different ground heights, constant offset");
    const auto previous=shift;
    Check(Floor(origins,0.,[](Point p,double& z){z=0.;return p.x<20;},shift,failed)==Result::NoFloor &&
          failed==1 && shift==previous,"missing second hit leaves both untouched");
    Check(Floor(origins,0.,[](Point p,double& z){z=p.z+100;return true;},shift,failed)==Result::NoFloor &&
          failed==0 && shift==previous,"overpass is not a floor");
    Check(Floor(origins,-10.,slope,shift,failed)==Result::Invalid && shift==previous,"negative height");
}
} // namespace

int main()
{
    Spacing(); LocalAxes(); Floors();
    if (!failures) std::puts("Sly 3 arrangement math passed");
    return failures?1:0;
}
