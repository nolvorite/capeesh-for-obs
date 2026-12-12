/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

namespace capeesh {

/* The caption video's size when OBS has more than one canvas: square, so it fits both shapes */
constexpr int SQUARE_SIZE = 1440;

/*
 * Whether OBS records more than the main canvas: the Aitum Vertical plugin ("vertical-canvas") is loaded,
 * or another canvas exists that's kept (not a preview / device canvas, which OBS doesn't save).
 */
bool hasExtraCanvas();

/*
 * The size caption videos are made at: 1440 × 1440 when there's a vertical / second canvas (one caption video
 * that suits both recordings), else OBS's output (scaled) size.
 */
void captionFrameSize(int &width, int &height);

} // namespace capeesh
