#pragma once

#include <memory>
#include <string>
#include <vector>

struct SW;
struct SCENE;
struct ALO;

namespace sly3 {

class SlyPlayerVariant
{
public:
    SlyPlayerVariant();
    ~SlyPlayerVariant();
    bool Load(const std::vector<std::string>& roots, const std::string& selected, std::string& error);
    bool Update(SW* world);
    void FilterPose(SW* world, SCENE& scene, const std::vector<ALO*>& owners) const;
    void Animate(SW* world, float time);
    static bool Check(const std::string& filename, const std::string& idleAnimation, std::string& error, bool authoredPose = false);

private:
    struct Data;
    std::unique_ptr<Data> m_data;
};

} // namespace sly3
