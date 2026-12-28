#pragma once
#include <obs.h>
#include <QString>

// "studiospace_cadre": a frame around one element of a scene.
// It draws another source (its "child": a camera, a photo, a video…) with:
//  - a shape: rectangle, rounded rectangle or ellipse / circle;
//  - a border (thickness in pixels of the element, colour);
//  - a picture mask (any PNG / JPG: white = seen, black = hidden, or its
//    transparency), inverted or not;
//  - an opacity.
// Each element of a scene gets its own frame source, so the same camera can
// be round in one scene and square in another.
namespace frame {
constexpr const char *kId = "studiospace_cadre";
void registerSource();

// New frame around child, with these settings (shape, radius, border…).
// Private source: the caller owns the returned reference.
obs_source_t *create(obs_source_t *child, obs_data_t *settings);
// The element inside a frame source; the source itself when it is not one.
// Borrowed pointer, no reference added.
obs_source_t *childOf(obs_source_t *source);
bool isFrame(obs_source_t *source);
}
