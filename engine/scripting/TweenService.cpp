#include "engine/scripting/TweenService.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace lego {

namespace {

constexpr float kPi     = 3.14159265358979323846f;
constexpr float kHalfPi = kPi * 0.5f;
constexpr float kTwoPi  = kPi * 2.0f;

float BounceOut(float t) {
    constexpr float n1 = 7.5625f;
    constexpr float d1 = 2.75f;
    if (t < 1.0f / d1) {
        return n1 * t * t;
    }
    if (t < 2.0f / d1) {
        t -= 1.5f / d1;
        return n1 * t * t + 0.75f;
    }
    if (t < 2.5f / d1) {
        t -= 2.25f / d1;
        return n1 * t * t + 0.9375f;
    }
    t -= 2.625f / d1;
    return n1 * t * t + 0.984375f;
}

float EvaluateEasingIn(int style, float t) {
    switch (style) {
        case 0: // Linear
            return t;
        case 1: // Sine
            return 1.0f - std::cos(t * kHalfPi);
        case 2: { // Back
            constexpr float s = 1.70158f;
            return t * t * ((s + 1.0f) * t - s);
        }
        case 3: // Quad
            return t * t;
        case 4: { // Quart
            const float t2 = t * t;
            return t2 * t2;
        }
        case 5: { // Quint
            const float t2 = t * t;
            return t2 * t2 * t;
        }
        case 6: // Bounce
            return 1.0f - BounceOut(1.0f - t);
        case 7: { // Elastic
            if (t <= 0.0f) return 0.0f;
            if (t >= 1.0f) return 1.0f;
            constexpr float p = 0.3f;
            return -std::pow(2.0f, 10.0f * (t - 1.0f)) * std::sin((t - 1.0f - p * 0.25f) * kTwoPi / p);
        }
        case 8: // Exponential
            return (t <= 0.0f) ? 0.0f : std::pow(2.0f, 10.0f * (t - 1.0f));
        case 9: // Circular
            return 1.0f - std::sqrt(std::max(0.0f, 1.0f - t * t));
        case 10: // Cubic
            return t * t * t;
        default:
            return t;
    }
}

} // namespace

float TweenService::EvaluateEasing(int easingStyle, int easingDirection, float alpha) {
    const float t = std::clamp(alpha, 0.0f, 1.0f);
    switch (easingDirection) {
        case 0: // In
            return EvaluateEasingIn(easingStyle, t);
        case 1: // Out
            return 1.0f - EvaluateEasingIn(easingStyle, 1.0f - t);
        case 2: // InOut
            if (t < 0.5f) return 0.5f * EvaluateEasingIn(easingStyle, 2.0f * t);
            return 1.0f - 0.5f * EvaluateEasingIn(easingStyle, 2.0f - 2.0f * t);
        default:
            return t;
    }
}

uint32_t TweenService::Create(entt::entity target, const TweenConfig& config, std::vector<TweenPropertyTrack> tracks) {
    const uint32_t id = static_cast<uint32_t>(m_slots.size() + 1);
    TweenSlot slot;
    slot.activeIndex          = -1;
    slot.stored.id            = id;
    slot.stored.target        = target;
    slot.stored.config        = config;
    slot.stored.state         = TweenPlaybackState::Begin;
    slot.stored.elapsed       = 0.0f;
    slot.stored.cyclesDone    = 0;
    slot.stored.reversing     = false;
    slot.stored.capturedStart = false;
    slot.stored.tracks        = std::move(tracks);
    m_slots.push_back(std::move(slot));
    return id;
}

void TweenService::CaptureStartValues(World& world, ActiveTween& tw) {
    if (!world.IsValid(tw.target)) return;
    auto& reg = world.Registry();

    for (auto& trk : tw.tracks) {
        switch (trk.kind) {
            case TweenPropKind::Position:
                if (reg.all_of<TransformComponent>(tw.target)) {
                    trk.v3Start = glm::vec3(world.GetWorldMatrix(tw.target)[3]);
                }
                break;
            case TweenPropKind::CFrame:
                if (reg.all_of<TransformComponent>(tw.target)) {
                    const glm::mat4 wm = world.GetWorldMatrix(tw.target);
                    trk.v3Start = glm::vec3(wm[3]);
                    trk.qStart  = glm::normalize(glm::quat_cast(glm::mat3(wm)));
                }
                break;
            case TweenPropKind::Size:
                if (const auto* tc = reg.try_get<TransformComponent>(tw.target)) trk.v3Start = tc->size;
                break;
            case TweenPropKind::Color:
                if (const auto* pc = reg.try_get<PartComponent>(tw.target)) trk.v3Start = pc->color;
                break;
            case TweenPropKind::Transparency:
                if (const auto* pc = reg.try_get<PartComponent>(tw.target)) trk.fStart = pc->transparency;
                break;
            case TweenPropKind::Volume:
                if (const auto* sc = reg.try_get<SoundComponent>(tw.target)) trk.fStart = sc->volume;
                break;
            case TweenPropKind::Pitch:
                if (const auto* sc = reg.try_get<SoundComponent>(tw.target)) trk.fStart = sc->pitch;
                break;
            case TweenPropKind::SunDirection:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->sunDirection;
                break;
            case TweenPropKind::SunColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->sunColor;
                break;
            case TweenPropKind::ShadowColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->shadowColor;
                break;
            case TweenPropKind::AmbientColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->ambientColor;
                break;
            case TweenPropKind::RimColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->rimColor;
                break;
            case TweenPropKind::RimStrength:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->rimStrength;
                break;
            case TweenPropKind::OutlineThickness:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->outlineThickness;
                break;
            case TweenPropKind::OutlineColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->outlineColor;
                break;
            case TweenPropKind::FogStart:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->fogStart;
                break;
            case TweenPropKind::FogEnd:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->fogEnd;
                break;
            case TweenPropKind::FogColor:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.v3Start = lc->fogColor;
                break;
            case TweenPropKind::BloomThreshold:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->bloomThreshold;
                break;
            case TweenPropKind::BloomIntensity:
                if (const auto* lc = reg.try_get<LightingComponent>(tw.target)) trk.fStart = lc->bloomIntensity;
                break;
            case TweenPropKind::AttrNumber:
                if (const auto* ac = reg.try_get<AttributesComponent>(tw.target)) {
                    if (auto it = ac->values.find(trk.attrName); it != ac->values.end() && it->second.type == AttributeType::Number) {
                        trk.fStart = static_cast<float>(it->second.n);
                    }
                }
                break;
            case TweenPropKind::AttrVector2:
                if (const auto* ac = reg.try_get<AttributesComponent>(tw.target)) {
                    if (auto it = ac->values.find(trk.attrName); it != ac->values.end() && it->second.type == AttributeType::Vector2) {
                        trk.v2Start = it->second.v2;
                    }
                }
                break;
            case TweenPropKind::AttrVector3:
                if (const auto* ac = reg.try_get<AttributesComponent>(tw.target)) {
                    if (auto it = ac->values.find(trk.attrName); it != ac->values.end() && it->second.type == AttributeType::Vector3) {
                        trk.v3Start = it->second.v3;
                    }
                }
                break;
            case TweenPropKind::AttrColor3:
                if (const auto* ac = reg.try_get<AttributesComponent>(tw.target)) {
                    if (auto it = ac->values.find(trk.attrName); it != ac->values.end() && it->second.type == AttributeType::Color3) {
                        trk.v3Start = it->second.v3;
                    }
                }
                break;
            case TweenPropKind::AttrCFrame:
                if (const auto* ac = reg.try_get<AttributesComponent>(tw.target)) {
                    if (auto it = ac->values.find(trk.attrName); it != ac->values.end() && it->second.type == AttributeType::CFrame) {
                        trk.v3Start = glm::vec3(it->second.cf[3]);
                        trk.qStart  = glm::normalize(glm::quat_cast(glm::mat3(it->second.cf)));
                    }
                }
                break;
        }
    }
    tw.capturedStart = true;
}

void TweenService::ApplyAlpha(World& world, PhysicsWorld* physics, const ActiveTween& tw, float alpha) {
    if (!world.IsValid(tw.target)) return;
    auto& reg = world.Registry();

    bool transformChanged = false;
    bool sizeChanged      = false;

    for (const auto& trk : tw.tracks) {
        switch (trk.kind) {
            case TweenPropKind::Position:
                if (reg.all_of<TransformComponent>(tw.target)) {
                    const glm::vec3 pos = glm::mix(trk.v3Start, trk.v3Goal, alpha);
                    const glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(world.GetWorldMatrix(tw.target))));
                    world.SetWorldTransform(tw.target, pos, rot);
                    transformChanged = true;
                }
                break;
            case TweenPropKind::CFrame:
                if (reg.all_of<TransformComponent>(tw.target)) {
                    const glm::vec3 pos = glm::mix(trk.v3Start, trk.v3Goal, alpha);
                    const glm::quat rot = glm::normalize(glm::slerp(trk.qStart, trk.qGoal, alpha));
                    world.SetWorldTransform(tw.target, pos, rot);
                    transformChanged = true;
                }
                break;
            case TweenPropKind::Size:
                if (auto* tc = reg.try_get<TransformComponent>(tw.target)) {
                    tc->size = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.01f));
                    transformChanged = true;
                    sizeChanged      = true;
                }
                break;
            case TweenPropKind::Color:
                if (auto* pc = reg.try_get<PartComponent>(tw.target)) {
                    pc->color = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                }
                break;
            case TweenPropKind::Transparency:
                if (auto* pc = reg.try_get<PartComponent>(tw.target)) {
                    pc->transparency = std::clamp(trk.fStart + (trk.fGoal - trk.fStart) * alpha, 0.0f, 1.0f);
                }
                break;
            case TweenPropKind::Volume:
                if (auto* sc = reg.try_get<SoundComponent>(tw.target)) {
                    sc->volume = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                }
                break;
            case TweenPropKind::Pitch:
                if (auto* sc = reg.try_get<SoundComponent>(tw.target)) {
                    sc->pitch = std::clamp(trk.fStart + (trk.fGoal - trk.fStart) * alpha, 0.1f, 4.0f);
                }
                break;
            case TweenPropKind::SunDirection:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) {
                    const glm::vec3 d = glm::mix(trk.v3Start, trk.v3Goal, alpha);
                    if (glm::length(d) > 1e-4f) lc->sunDirection = glm::normalize(d);
                }
                break;
            case TweenPropKind::SunColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->sunColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::ShadowColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->shadowColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::AmbientColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->ambientColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::RimColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->rimColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::RimStrength:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->rimStrength = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::OutlineThickness:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->outlineThickness = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::OutlineColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->outlineColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::FogStart:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->fogStart = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::FogEnd:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->fogEnd = std::max(0.1f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::FogColor:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->fogColor = glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f));
                break;
            case TweenPropKind::BloomThreshold:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->bloomThreshold = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::BloomIntensity:
                if (auto* lc = reg.try_get<LightingComponent>(tw.target)) lc->bloomIntensity = std::max(0.0f, trk.fStart + (trk.fGoal - trk.fStart) * alpha);
                break;
            case TweenPropKind::AttrNumber:
                reg.get_or_emplace<AttributesComponent>(tw.target).values[trk.attrName] =
                    AttributeValue::MakeNumber(static_cast<double>(trk.fStart + (trk.fGoal - trk.fStart) * alpha));
                break;
            case TweenPropKind::AttrVector2:
                reg.get_or_emplace<AttributesComponent>(tw.target).values[trk.attrName] =
                    AttributeValue::MakeVector2(glm::mix(trk.v2Start, trk.v2Goal, alpha));
                break;
            case TweenPropKind::AttrVector3:
                reg.get_or_emplace<AttributesComponent>(tw.target).values[trk.attrName] =
                    AttributeValue::MakeVector3(glm::mix(trk.v3Start, trk.v3Goal, alpha));
                break;
            case TweenPropKind::AttrColor3:
                reg.get_or_emplace<AttributesComponent>(tw.target).values[trk.attrName] =
                    AttributeValue::MakeColor3(glm::max(glm::mix(trk.v3Start, trk.v3Goal, alpha), glm::vec3(0.0f)));
                break;
            case TweenPropKind::AttrCFrame: {
                const glm::vec3 pos = glm::mix(trk.v3Start, trk.v3Goal, alpha);
                const glm::quat rot = glm::normalize(glm::slerp(trk.qStart, trk.qGoal, alpha));
                reg.get_or_emplace<AttributesComponent>(tw.target).values[trk.attrName] =
                    AttributeValue::MakeCFrame(glm::translate(glm::mat4(1.0f), pos) * glm::mat4_cast(rot));
                break;
            }
        }
    }

    if (transformChanged && physics && reg.all_of<PhysicsBodyComponent>(tw.target)) {
        physics->SyncEntityTransform(world, tw.target, sizeChanged);
    }
}

void TweenService::DeactivateAt(size_t activeIdx, TweenPlaybackState newState, bool resetProgress) {
    ActiveTween finished = std::move(m_active[activeIdx]);

    // Swap-pop in O(1) to keep m_active tightly packed
    const size_t lastIdx = m_active.size() - 1;
    if (activeIdx != lastIdx) {
        m_active[activeIdx] = std::move(m_active[lastIdx]);
        m_slots[m_active[activeIdx].id - 1].activeIndex = static_cast<int>(activeIdx);
    }
    m_active.pop_back();

    finished.state = newState;
    if (resetProgress) {
        finished.elapsed       = 0.0f;
        finished.cyclesDone    = 0;
        finished.reversing     = false;
        finished.capturedStart = false;
    }

    TweenSlot& slot  = m_slots[finished.id - 1];
    slot.activeIndex = -1;
    slot.stored      = std::move(finished);
}

void TweenService::Play(World& world, uint32_t id) {
    if (id == 0 || id > m_slots.size()) return;
    TweenSlot& slot = m_slots[id - 1];

    if (slot.activeIndex >= 0) {
        // Already active: restart from current property values
        ActiveTween& tw = m_active[static_cast<size_t>(slot.activeIndex)];
        tw.elapsed       = 0.0f;
        tw.cyclesDone    = 0;
        tw.reversing     = false;
        tw.capturedStart = false;
        tw.state         = (tw.config.delayTime > 0.0f) ? TweenPlaybackState::Delayed : TweenPlaybackState::Playing;
        if (tw.state == TweenPlaybackState::Playing) CaptureStartValues(world, tw);
        return;
    }

    ActiveTween tw = std::move(slot.stored);
    if (!world.IsValid(tw.target)) {
        slot.stored = std::move(tw);
        return;
    }

    const bool resumingPaused = (tw.state == TweenPlaybackState::Paused && tw.capturedStart);
    if (!resumingPaused) {
        tw.elapsed       = 0.0f;
        tw.cyclesDone    = 0;
        tw.reversing     = false;
        tw.capturedStart = false;
        tw.state         = (tw.config.delayTime > 0.0f) ? TweenPlaybackState::Delayed : TweenPlaybackState::Playing;
        if (tw.state == TweenPlaybackState::Playing) CaptureStartValues(world, tw);
    } else {
        tw.state = TweenPlaybackState::Playing;
    }

    slot.activeIndex = static_cast<int>(m_active.size());
    m_active.push_back(std::move(tw));
}

void TweenService::Pause(uint32_t id) {
    if (id == 0 || id > m_slots.size()) return;
    const int idx = m_slots[id - 1].activeIndex;
    if (idx < 0) return;
    DeactivateAt(static_cast<size_t>(idx), TweenPlaybackState::Paused, false);
}

bool TweenService::Cancel(uint32_t id) {
    if (id == 0 || id > m_slots.size()) return false;
    TweenSlot& slot = m_slots[id - 1];
    if (slot.activeIndex >= 0) {
        DeactivateAt(static_cast<size_t>(slot.activeIndex), TweenPlaybackState::Cancelled, true);
        return true;
    }
    if (slot.stored.state == TweenPlaybackState::Paused) {
        slot.stored.state         = TweenPlaybackState::Cancelled;
        slot.stored.elapsed       = 0.0f;
        slot.stored.cyclesDone    = 0;
        slot.stored.reversing     = false;
        slot.stored.capturedStart = false;
        return true;
    }
    return false;
}

void TweenService::CancelForEntity(entt::entity entity, std::vector<TweenCompletionEvent>& outCancelled) {
    for (size_t i = m_active.size(); i-- > 0; ) {
        if (m_active[i].target == entity) {
            const uint32_t id = m_active[i].id;
            DeactivateAt(i, TweenPlaybackState::Cancelled, true);
            outCancelled.push_back(TweenCompletionEvent{id, TweenPlaybackState::Cancelled});
        }
    }
}

void TweenService::Step(World& world, PhysicsWorld* physics, float dt, std::vector<TweenCompletionEvent>& outCompleted) {
    if (m_active.empty() || dt < 0.0f) return;

    // Iterate backwards so swap-pop on completion never skips an active tween!
    for (size_t i = m_active.size(); i-- > 0; ) {
        ActiveTween& tw = m_active[i];
        if (!world.IsValid(tw.target)) {
            const uint32_t id = tw.id;
            DeactivateAt(i, TweenPlaybackState::Cancelled, true);
            outCompleted.push_back(TweenCompletionEvent{id, TweenPlaybackState::Cancelled});
            continue;
        }

        float remainingDt = dt;

        // 1. Handle Delay phase
        if (tw.state == TweenPlaybackState::Delayed) {
            tw.elapsed += remainingDt;
            if (tw.elapsed < tw.config.delayTime) {
                continue;
            }
            remainingDt = tw.elapsed - tw.config.delayTime;
            tw.elapsed  = 0.0f;
            tw.state    = TweenPlaybackState::Playing;
            if (!tw.capturedStart) {
                CaptureStartValues(world, tw);
            }
        }

        // 2. Zero-duration instant tween
        if (tw.config.time <= 1e-6f) {
            ApplyAlpha(world, physics, tw, tw.config.reverses ? 0.0f : 1.0f);
            const uint32_t id = tw.id;
            DeactivateAt(i, TweenPlaybackState::Completed, true);
            outCompleted.push_back(TweenCompletionEvent{id, TweenPlaybackState::Completed});
            continue;
        }

        // 3. Advance Playing phase
        tw.elapsed += remainingDt;

        bool finishedAll = false;
        while (tw.elapsed >= tw.config.time) {
            tw.elapsed -= tw.config.time;

            if (tw.config.reverses && !tw.reversing) {
                tw.reversing = true;
                continue;
            }

            // Completed one full cycle
            tw.reversing = false;
            ++tw.cyclesDone;

            const bool infinite = (tw.config.repeatCount < 0);
            const int totalCycles = 1 + tw.config.repeatCount;
            if (!infinite && tw.cyclesDone >= totalCycles) {
                finishedAll = true;
                break;
            }

            // Next cycle begins (with delay if delayTime > 0)
            if (tw.config.delayTime > 0.0f) {
                tw.state = TweenPlaybackState::Delayed;
                if (tw.elapsed < tw.config.delayTime) {
                    ApplyAlpha(world, physics, tw, tw.config.reverses ? 0.0f : 1.0f);
                    break;
                }
                tw.elapsed -= tw.config.delayTime;
                tw.state = TweenPlaybackState::Playing;
            }
        }

        if (finishedAll) {
            ApplyAlpha(world, physics, tw, tw.config.reverses ? 0.0f : 1.0f);
            const uint32_t id = tw.id;
            DeactivateAt(i, TweenPlaybackState::Completed, true);
            outCompleted.push_back(TweenCompletionEvent{id, TweenPlaybackState::Completed});
            continue;
        }

        if (tw.state == TweenPlaybackState::Playing) {
            const float norm  = std::clamp(tw.elapsed / tw.config.time, 0.0f, 1.0f);
            const float curve = tw.reversing ? (1.0f - norm) : norm;
            const float alpha = EvaluateEasing(tw.config.easingStyle, tw.config.easingDirection, curve);
            ApplyAlpha(world, physics, tw, alpha);
        }
    }
}

TweenPlaybackState TweenService::GetState(uint32_t id) const {
    if (id == 0 || id > m_slots.size()) return TweenPlaybackState::Cancelled;
    const TweenSlot& slot = m_slots[id - 1];
    return (slot.activeIndex >= 0) ? m_active[static_cast<size_t>(slot.activeIndex)].state : slot.stored.state;
}

entt::entity TweenService::GetTarget(uint32_t id) const {
    if (id == 0 || id > m_slots.size()) return entt::null;
    const TweenSlot& slot = m_slots[id - 1];
    return (slot.activeIndex >= 0) ? m_active[static_cast<size_t>(slot.activeIndex)].target : slot.stored.target;
}

const TweenConfig* TweenService::GetConfig(uint32_t id) const {
    if (id == 0 || id > m_slots.size()) return nullptr;
    const TweenSlot& slot = m_slots[id - 1];
    return (slot.activeIndex >= 0) ? &m_active[static_cast<size_t>(slot.activeIndex)].config : &slot.stored.config;
}

void TweenService::Clear() {
    m_active.clear();
    m_slots.clear();
}

} // namespace lego
