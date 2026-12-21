#pragma once

// Map (scene pixel x, y, depth - 1, 1) straight to last frame's position:
// rows give u * w, v * w and w. Composing the cameras here in doubles saves
// two matrix products per pixel. Depth stays relative to the far plane,
// where most of the scene is, to keep its float precision.
static inline void motion_reproject(float out[12], const float inverse[16], const float previous[16],
                                    const float guest[3], float width, float height)
{
    static const int source[3] = {0, 1, 3};
    const double column[4] = {(double)guest[0] / width, (double)guest[1] / height, guest[2], 1};
    const double row[3] = {1.0 / guest[0], 1.0 / guest[1], 1};
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++) {
            double sum = 0;
            for (int j = 0; j < 4; j++)
                sum += (double)previous[j * 4 + source[r]] * inverse[k * 4 + j];
            out[r * 4 + k] = (float)(sum * column[k] * row[r]);
        }
}
