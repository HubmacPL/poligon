#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "poligon/world/land.h"

namespace poligon {

// What was painted on a level's land with brushes: strokes, in the order they were made, in a text file of
// their own beside the level ("strokes NAME.strokes" in the level). They are put over the land's patches as
// those are read (LandWithStrokes), so the cooked land stays as it is and only patches a stroke touches are
// computed again.
//
//     poligon-strokes 1
//     stroke raise
//     radius 20
//     strength 3          # meters in the middle; below zero lowers
//     falloff 1           # the share of the radius over which it fades, from 0 (a hard edge) to 1
//     points 120 40 125 48 131 60
//     end
//     stroke flatten      # strength 0 to 1: how much of the way to `height`
//     height 101.5
//     ...
//     stroke smooth       # strength 0 to 1
//     stroke ground ground/forest_floor    # strength 0 to 1: how much of that layer (by its texture)
//     stroke clear        # takes plants and ground cover away; "stroke clear trees/pine" that kind alone
//     stroke plant trees/pine              # strength 0 to 1 of the kind's density, whatever its conditions
//
// A stroke with amounts is one drawn by hand with a brush that works while it is held: the seconds it was
// held at each point. It raises by strength meters per second; of the others, strength is how fast it works.
//
//     points 120 40 121.5 40.2
//     amounts 0.8 0.05
//
// Positions are the map's x and z in meters. A stroke acts by the distance to the line through its points,
// so it is the same however finely it was drawn. What the generator made of water, moisture, flow, sediment
// and rock stays as it was generated.
struct LandStroke {
    enum class Kind { Raise, Flatten, Smooth, Ground, Clear, Plant };
    Kind kind = Kind::Raise;
    float radius = 10.0f;
    float strength = 1.0f;
    float falloff = 1.0f;
    float height = 0.0f;  // of Flatten
    std::string what;     // the ground layer's texture, or the kind of plant; empty for Clear: everything
    std::vector<glm::vec2> points;
    std::vector<float> amounts;  // none, or one for each point

    bool IsHeld() const { return !amounts.empty(); }
    // How strongly it acts at a place: 1 in its middle, 0 from `radius` on. Held: all its seconds there.
    float GetWeight(glm::vec2 place) const;
    // How much of the way it goes there, 0 to 1 (not of Raise).
    float GetShare(glm::vec2 place) const;
    // How it fades with the distance from a point, in shares of the radius.
    float GetFade(float share) const;
    bool IsHeight() const { return kind == Kind::Raise || kind == Kind::Flatten || kind == Kind::Smooth; }
    // The rectangle outside which it does nothing.
    void GetBounds(glm::vec2& low, glm::vec2& high) const;
};

// Shared, so that a history of them costs little.
using LandStrokes = std::vector<std::shared_ptr<const LandStroke>>;

const char* GetLandStrokeName(LandStroke::Kind kind);
bool FindLandStrokeKind(const std::string& name, LandStroke::Kind& kind);
// Heights changed by one held point of a stroke: over the points x0 to x1, z0 to z1 of the map, with `get` as
// they were and `set`. For tools that show a stroke while it is drawn; the land does the same with it later.
void PutLandDab(const LandStroke& stroke, glm::vec2 point, float seconds, float spacing, int x0, int z0, int x1, int z1,
                const std::function<float(int x, int z)>& get, const std::function<void(int x, int z, float height)>& set);
// The strokes that change heights (raise, flatten, smooth), in order, over one height map: the whole land, or a
// window of it (HeightMap::first_x, first_z). Used to lay water on the land as its brushes left it.
void PutLandStrokes(const LandStrokes& strokes, HeightMap& map);
// What is wrong with a stroke; empty: nothing.
std::string CheckLandStroke(const LandStroke& stroke);
// Errors name the line.
bool ParseLandStrokes(const std::string& text, LandStrokes& strokes, std::string& error);
std::string WriteLandStrokes(const LandStrokes& strokes);
bool LoadLandStrokes(const std::string& path, LandStrokes& strokes, std::string& error);

// A land with strokes over it. Any thread may ask for patches while strokes are exchanged on the main thread;
// what is loaded of a changed patch must then be loaded again (WorldStreamer::Reload).
class LandWithStrokes : public LandSource {
public:
    // `layers`: the level's ground layers, in the order of the patches' weights.
    LandWithStrokes(LandSource& base, const std::vector<GroundLayer>& layers, LandStrokes strokes, int kept_patches = 32);
    ~LandWithStrokes() override;

    // Takes other strokes; the patches that are not as before. Main thread.
    std::set<PatchCoord> SetStrokes(const LandStrokes& strokes);
    LandStrokes GetStrokes() const;
    // For showing a stroke while it is drawn: a patch's layer weights with a ground stroke over them; and the
    // patches a stroke has to do with.
    void MakeGround(const LandStroke& stroke, PatchCoord patch, Image (&weights)[2]);
    std::set<PatchCoord> FindTouched(const LandStroke& stroke) const;

    // The background (the far land, and heights outside loaded patches) has the strokes it was made with;
    // the occlusion floor those of now, never too high.
    const LandInfo& GetInfo() const override;
    std::shared_ptr<const LandPatch> GetPatch(PatchCoord patch) override;
    std::shared_ptr<const LandPatch> FindPatch(PatchCoord patch) const override;

    // The share of what grows by rules that the strokes leave at a place (Clear), and how much of a kind they
    // add there (Plant); any thread.
    float GetKeptShare(glm::vec2 place, const std::string& kind) const;
    float GetAddedShare(glm::vec2 place, const std::string& kind) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
