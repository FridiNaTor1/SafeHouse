// The game's skeleton maps: see skelmap.h.
#include "skelmap.h"

#include <cstdlib>

#include "havok_native.h"
#include "havok_ps3_2011.h"
#include "hkx.h"

namespace cane::sly4 {

namespace {
// a QSTRANSFORM member (12 floats: translation xyz w, rotation xyzw, scale xyz w)
world::Qs qs(const hp::hk::Object& o, const char* member) {
    world::Qs q;
    const std::vector<float>* f = o.vec(member);
    if (!f || f->size() < 11) return q;
    q.t = {(*f)[0], (*f)[1], (*f)[2]};
    q.r = {(*f)[4], (*f)[5], (*f)[6], (*f)[7]};
    q.s = {(*f)[8], (*f)[9], (*f)[10]};
    return q;
}
}  // namespace

std::vector<world::SkeletonMapper> ReadSkeletonMappers(const hp::Bytes& data, std::string* error) {
    std::vector<world::SkeletonMapper> out;
    try {
        hp::Bytes file = data;
        if (hp::hkn::isNative(data.data(), data.size())) {
            uint32_t codec = 0;
            file = hp::hkn::tailForm(data, &codec);
            if (codec == 6) {
                auto be = hp::hk::packfileSwapped(file, hp::hk::ps3Havok2011Layout());
                if (!be) throw std::runtime_error("the packfile tail does not convert");
                file = std::move(*be);
            }
        }
        const hp::hk::ClassLayout& layout = hp::hk::ps3Havok2011Layout();
        const hp::hk::Doc doc = hp::hk::read(file, layout);
        for (const hp::hk::Object* m : doc.all("hkaSkeletonMapper", layout)) {
            const hp::hk::Value* mv = m->get("mapping");
            if (!mv || !mv->st) continue;
            const hp::hk::Object& d = *mv->st;
            world::SkeletonMapper sm;
            auto bones = [](const hp::hk::Object* sk, std::vector<std::string>& out) {
                if (const hp::hk::Value* v = sk ? sk->get("bones") : nullptr)
                    for (const hp::hk::Value& e : v->a) out.push_back(e.st ? e.st->s("name") : std::string());
            };
            if (const hp::hk::Object* a = doc.obj(d.get("skeletonA"))) sm.skeletonA = a->s("name"), bones(a, sm.bonesA);
            if (const hp::hk::Object* b = doc.obj(d.get("skeletonB"))) sm.skeletonB = b->s("name"), bones(b, sm.bonesB);
            if (const hp::hk::Value* v = d.get("simpleMappings"))
                for (const hp::hk::Value& e : v->a)
                    if (e.st) sm.simple.push_back({int(e.st->i("boneA", -1)), int(e.st->i("boneB", -1)), qs(*e.st, "aFromBTransform")});
            if (const hp::hk::Value* v = d.get("chainMappings"))
                for (const hp::hk::Value& e : v->a)
                    if (e.st)
                        sm.chains.push_back({int(e.st->i("startBoneA", -1)), int(e.st->i("endBoneA", -1)), int(e.st->i("startBoneB", -1)),
                                             int(e.st->i("endBoneB", -1)), qs(*e.st, "startAFromBTransform"), qs(*e.st, "endAFromBTransform")});
            if (const hp::hk::Value* v = d.get("unmappedBones")) {
                if (v->k == hp::hk::Value::Ints)
                    for (int64_t b : v->ints) sm.unmapped.push_back(int(b));
                else
                    for (const hp::hk::Value& e : v->a) sm.unmapped.push_back(int(e.asInt(-1)));
            }
            sm.extractedMotion = qs(d, "extractedMotionMapping");
            sm.keepUnmappedLocal = d.i("keepUnmappedLocal", 1) != 0;
            sm.type = int(d.i("mappingType", 0));
            out.push_back(std::move(sm));
        }
        if (std::getenv("SLY4_SKELMAP_DUMP")) std::fprintf(stderr, "%s\n", hp::hk::dumpDoc(doc, 400).c_str());
    } catch (const std::exception& e) {
        if (error) *error = e.what();
    }
    return out;
}

}  // namespace cane::sly4
