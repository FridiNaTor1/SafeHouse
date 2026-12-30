// Standalone C++20. Uses the converter's existing nlohmann include directory.
// No renderer, SDK process, game or external installation needed.
#include "../game/editor_inventory_index.h"

#include <cstdio>
#include <sstream>

namespace
{
using namespace edimpl::inventory;
int failures=0;
void Check(bool ok,const char* name)
{
    if (!ok) { std::fprintf(stderr,"FAIL %s\n",name); ++failures; }
}
void Number(std::string& data,unsigned n,unsigned bytes)
{
    for (unsigned i=0;i<bytes;++i) data.push_back(char((n>>(8*i))&255));
}

void WorldSources()
{
    ce::WorldEntry candidate;
    candidate.index="Worlds/fixture/fixture.world.json";
    int count=1,live=1; // the current world is loaded directly
    for (int id=0;id<40;++id)
    {
        candidate.record=id;
        candidate.code=id==0 ? "dvd_menu" : id==1 ? "sampler_menu" : "fixture";
        if (!IndexSource(candidate,3)) continue;
        ++count;
        if (!BrowseOnly(id,candidate.code)) ++live;
    }
    Check(count==39 && live==38,"38 playable sources plus one read-only DVD index");
    Check(BrowseOnly(0,"fixture") && BrowseOnly(3,"dvd_menu") && BrowseOnly(3,"sampler_menu") &&
          !BrowseOnly(3,"v_ext"),"menu protection by code and record");
    candidate.record=3;
    Check(!IndexSource(candidate,3),"do not duplicate the active world");
    candidate.indexBase="private";
    Check(!IndexSource(candidate,4),"project sources excluded");
    candidate.indexBase.clear(); candidate.index.clear();
    Check(!IndexSource(candidate,4),"ignore sources missing an index");
}

void Graphics()
{
    // One streamed image with both a filter and a condition, followed by a
    // bulk image. Different dimensions catch reordered width / height fields.
    std::string source;
    auto u8=[&](unsigned v){Number(source,v,1);};
    auto u16=[&](unsigned v){Number(source,v,2);};
    auto u32=[&](unsigned v){Number(source,v,4);};
    u32(2);u16(0);
    u32(2+24+6+4+24); u16(2);
    u32(701);u8(3);u8(0);u8(1);u8(1);u16(32);u16(64);u32(0);u32(4);u32(0);
    u16(0);u32(0);u32(0);
    u32(702);u8(1);u8(0);u8(0);u8(0);u16(16);u16(8);u32(0);u32(0x10000);u32(0);
    u32(2);u16(0);u32(2);u16(0);
    u8(2);u16(0xffff);u16(3);source.append(36,0);
    u16(1);u32(801);source.append(19,0);u8(1);u8(0xff);
    u32(9);u16(0);u8(2);u8(1);u16(0);u16(1);u16(0xffff);
    const auto parse=[](const std::string& block,std::vector<SurfaceIndex>& out) {
        std::istringstream input(block,std::ios::binary);
        return GraphicsHeaders(input,block.size(),out);
    };
    std::vector<SurfaceIndex> surfaces;
    Check(parse(source,surfaces),"single-player graphics table");
    Check(surfaces.size()==3 && surfaces[0].id==701 && surfaces[0].width==32 &&
        surfaces[0].height==64 && surfaces[1].id==702 && surfaces[2].id==801 && surfaces[2].material,
        "stable texture and material IDs, streamed and bulk storage");
    for (size_t n=0;n<source.size();++n)
    {
        std::vector<SurfaceIndex> incomplete;
        Check(!parse(source.substr(0,n),incomplete) && incomplete.empty(),"truncation cannot publish partial rows");
    }
    source[3]=char(0x7f);
    Check(!parse(source,surfaces),"overlarge table rejected");
}

void Catalog()
{
    const Address post{328,0,153418,47},table{329,0,153418,47};
    ce::GroupInfo group;
    group.index=328;
    ce::ObjRecord record;
    record.cid=47; record.oid=153418;
    group.objects.push_back(record);
    Check(Matches(group,post) && !Matches(group,table),"same OID, two groups");
    Check(!Matches(group,{328,1,153418,47}) && !Matches(group,{328,0,153418,8}),"row and class identity");
    auto make=[&] {
        Level level;
        level.groupCount=330;
        level.record=3; level.code="v_ext"; level.fnv64="cd379d81af131f1d";
        Item row; row.at=post; row.collection="v_lamp_post"; level.items.push_back(row);
        return level;
    };
    Json item={{"name","Lamp post"},{"search","lamp"},{"collection","untrusted"},
        {"group",328},{"row",0},{"oid",153418},{"cid",47},{"area",0},{"image",0},{"width",0},{"height",0}};
    Json original={{"version",Version},{"record",3},{"code","v_ext"},{"fnv64","cd379d81af131f1d"},
        {"region","Europe"},{"items",Json::array({item})}};
    auto load=[](Level& stage,const Json& j) {return ReadCatalog(j,stage,"Europe",15,16,21);};
    Level stage=make();
    Check(load(stage,original) && stage.exact && stage.items.size()==1 &&
        stage.items[0].collection=="v_lamp_post" && stage.items[0].image==0,"index owns the source identity");
    for (const char* field:{"version","record","code","fnv64","region"})
    {
        auto wrong=original;
        wrong[field]=std::string(field)=="region"?"USA":"wrong";
        stage=make();
        Check(!load(stage,wrong) && !stage.exact && stage.items.size()==1,"stale / cross-region cache");
    }
    auto moved=original;
    moved["items"][0]["group"]=329;
    stage=make();
    Check(!load(stage,moved) && !stage.exact && stage.items.size()==1 && stage.items[0].at==post,
        "an unknown address cannot empty the source index");
    auto empty=original;
    empty["items"]=Json::array();
    Check(!load(stage,empty) && !stage.exact && stage.items.size()==1,"empty result cannot replace the index");
    auto duplicate=original;
    duplicate["items"].push_back(item);
    Check(!load(stage,duplicate) && stage.items[0].image==-1 && !stage.exact,
        "repeated source row rejected atomically");
    auto partial=original;
    partial["items"].push_back(moved["items"][0]);
    Check(!load(stage,partial) && stage.items[0].image==-1 && !stage.exact,
        "bad final row cannot commit earlier rows");
    auto wrongClass=original;
    wrongClass["items"][0]["cid"]=8;
    Check(!load(stage,wrongClass) && !stage.exact,"class mismatch");
    stage=make();
    Item cafe;
    cafe.at=table; cafe.name="Cafe table"; cafe.collection="v_lamp_table";
    stage.items.push_back(cafe);
    stage.failed=true;
    Check(load(stage,original) && stage.exact && !stage.failed && stage.items.size()==2 &&
        stage.items[0].loaded && !stage.items[1].loaded && stage.items[1].at==table &&
        stage.items[1].name=="Cafe table" && stage.items[1].image==-1,
        "a filtered live world preserves missing source rows");
    partial["items"][1]["image"]=1;
    Check(load(stage,partial) && stage.items.size()==2 && stage.items[1].collection=="v_lamp_table" &&
        stage.items[0].image==0 && stage.items[1].image==1,"same OID in distinct groups is valid");
    Check(!load(stage,duplicate) && stage.exact && stage.items[1].image==1,
        "last accepted catalog survives a failed refresh");
    Check(load(stage,original) && !stage.items[1].loaded && stage.items[1].image==-1,
        "stale thumbnail removed when the row leaves the live scene");
    auto texture=item;
    texture["area"]=15; texture["row"]=-1; texture["cid"]=0;
    texture["width"]=64; texture["height"]=32; texture["image"]=2;
    auto imageList=original;
    imageList["items"].push_back(texture);
    stage=make();
    Check(load(stage,imageList) && stage.items.size()==2,"live surface before graphic headers");
    Item surface;
    surface.at={328,-1,153418,0}; surface.area=15;
    auto material=surface; material.area=16;
    auto otherSurface=surface; otherSurface.at.group=329;
    MergeGraphics(stage,{surface,material,otherSurface});
    Check(stage.items.size()==4 && stage.items[1].image==2 && !stage.items[2].loaded,
        "late headers preserve material type, group and live texture");
    stage=make();
    MergeGraphics(stage,{material,otherSurface,surface});
    Check(load(stage,imageList) && stage.items.size()==4 && stage.items[3].image==2 &&
        !stage.items[2].loaded,"late live scan keeps indexed surfaces and row order");
    imageList["items"].push_back(texture);
    Check(!load(stage,imageList) && stage.items.size()==4,"duplicate surface rejected");
    imageList["items"][2]["group"]=330;
    Check(!load(stage,imageList),"foreign surface group rejected");

    auto reply=original;
    reply["action"]="scan"; reply["ticket"]=41; reply["ok"]=false;
    Check(CheckReply(reply,stage,"Europe",42,false)==Reply::Pending,
        "stale error cannot fail the retry");
    reply["ticket"]=42;
    Check(CheckReply(reply,stage,"Europe",42,false)==Reply::Failed,"current error propagated once");
    reply["ok"]=true;
    Check(CheckReply(reply,stage,"Europe",42,false)==Reply::Ready,"matching retry accepted");
    Check(CheckReply(reply,stage,"Europe",42,true)==Reply::Failed &&
        CheckReply(reply,stage,"USA",42,false)==Reply::Failed,"wrong action or region refused");
    Check(CheckReply(reply,stage,"Europe",0,false)==Reply::Pending,"cancelled reply ignored");
    auto badImage=original;
    badImage["items"][0]["image"]=MaxRows;
    stage=make();
    Check(!load(stage,badImage) && !stage.exact,"out of range thumbnail");
    auto badSurface=original;
    badSurface["items"][0]["area"]=15;
    stage=make();
    Check(!load(stage,badSurface),"surfaces cannot masquerade as placeable objects");
    auto terms=Terms("v_ext LAMP post 153418");
    Check(Contains(terms,Words("v_lamp_post 153418"),Words("v_ext"),"props"),"collection + world + ID");
    Check(!Contains(terms,Words("v_lamp_table 153418"),Words("v_ext"),"props"),"other collection rejected");
    std::vector<int> ids;
    Check(Images(Json::array({0,0,5}),ids) && ids==std::vector<int>({0,5}),"image zero, deduplication");
    ids.clear();
    Check(!Images(Json::array({-1}),ids) && !Images(Json::array({"../0"}),ids) &&
          !Images(Json(std::vector<int>(33,0)),ids),"batch and ID limits");
}
} // namespace

int main()
{
    WorldSources(); Graphics(); Catalog();
    if (!failures) std::puts("Sly 3 inventory metadata and thumbnail contracts passed");
    return failures?1:0;
}
