#include "fmod/fev/fev_restore.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace lu::assets {

namespace {

float saved_by_designer(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", static_cast<double>(v));
    return std::strtof(text, nullptr);
}

// Events by the path of their groups and their name; repeats are told apart by their order.
template <class Group, class Event>
void collect(Group& g, const std::string& path, std::map<std::pair<std::string, int>, Event*>& out) {
    const std::string here = path + g.name + "\x1f";
    for (auto& e : g.events) {
        int n = 0;
        while (out.count({here + e.name, n})) ++n;
        out[{here + e.name, n}] = &e;
    }
    for (auto& s : g.subgroups) collect(s, here, out);
}

bool same(const FevEffectEnvelopePoint& a, const FevEffectEnvelopePoint& b) {
    return a.position == b.position && a.value == b.value && a.curve_shape == b.curve_shape;
}

} // namespace

size_t fev_restore_rounded_points(FevFile& built, const FevFile& original) {
    std::map<std::pair<std::string, int>, FevEvent*> events;
    std::map<std::pair<std::string, int>, const FevEvent*> before;
    for (auto& g : built.event_groups) collect(g, "", events);
    for (const auto& g : original.event_groups) collect(g, "", before);

    size_t changed = 0;
    // A RIFF file's curves share one table of points: what each slot's users want there.
    struct Slot {
        std::optional<FevEffectEnvelopePoint> point;
        bool disputed = false;
    };
    std::map<uint32_t, Slot> slots;

    for (auto& [key, event] : events) {
        const auto it = before.find(key);
        for (size_t l = 0; l < event->layers.size(); ++l) {
            const FevLayer* was = it != before.end() && l < it->second->layers.size() ? &it->second->layers[l] : nullptr;
            // Effects by what they are, and their order among equals.
            using Effect = std::tuple<std::string, int32_t, int32_t, int>;
            std::map<Effect, const FevEffectEnvelope*> effects;
            auto effect_key = [](const FevEffectEnvelope& e, auto& seen) {
                Effect k{e.name, e.dsp_effect_index, e.control_parameter_index, 0};
                std::get<3>(k) = seen[k]++;
                return k;
            };
            std::map<Effect, int> seen_before, seen;
            if (was)
                for (const auto& e : was->effect_envelopes) effects[effect_key(e, seen_before)] = &e;

            for (auto& e : event->layers[l].effect_envelopes) {
                const auto match = effects.find(effect_key(e, seen));
                size_t next = 0;  // the points of a curve are in order
                for (size_t i = 0; i < e.points.size(); ++i) {
                    FevEffectEnvelopePoint want = e.points[i];
                    if (match != effects.end()) {
                        const auto& points = match->second->points;
                        for (size_t k = next; k < points.size(); ++k) {
                            const auto& p = points[k];
                            if (p.curve_shape != want.curve_shape) continue;
                            const bool position = p.position == want.position || saved_by_designer(p.position) == want.position;
                            const bool value = p.value == want.value || saved_by_designer(p.value) == want.value;
                            if (!position || !value) continue;
                            want.position = p.position;
                            want.value = p.value;
                            next = k + 1;
                            break;
                        }
                    }
                    if (i < e.point_indices.size()) {
                        Slot& s = slots[e.point_indices[i]];
                        if (s.point && !same(*s.point, want)) s.disputed = true;
                        s.point = want;
                    } else if (!same(e.points[i], want)) {
                        e.points[i] = want;
                        ++changed;
                    }
                }
            }
        }
    }

    if (slots.empty()) return changed;
    for (const auto& [index, s] : slots) {
        if (s.disputed || index >= built.riff.eprp_points.size() || same(built.riff.eprp_points[index], *s.point)) continue;
        built.riff.eprp_points[index] = *s.point;
        ++changed;
    }
    for (auto& [key, event] : events)
        for (auto& l : event->layers)
            for (auto& e : l.effect_envelopes)
                for (size_t i = 0; i < e.point_indices.size() && i < e.points.size(); ++i)
                    if (e.point_indices[i] < built.riff.eprp_points.size())
                        e.points[i] = built.riff.eprp_points[e.point_indices[i]];
    return changed;
}

} // namespace lu::assets
