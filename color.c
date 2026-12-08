#include "color.h"

rgb_t color_hsv_to_rgb(hsv_t hsv)
{
    uint32_t h = hsv.h % HUE_MAX;
    uint32_t s = hsv.s;
    uint32_t v = (uint32_t)hsv.v * RGB_MAX / BRIGHTNESS_MAX;

    uint32_t sector = h / 60;
    uint32_t rest   = h % 60;

    uint32_t p = v * (SATURATION_MAX - s) / SATURATION_MAX;
    uint32_t q = v * (SATURATION_MAX - s * rest / 60) / SATURATION_MAX;
    uint32_t t = v * (SATURATION_MAX - s * (60 - rest) / 60) / SATURATION_MAX;

    rgb_t rgb;

    switch (sector)
    {
        case 0:  rgb = (rgb_t){ v, t, p }; break;
        case 1:  rgb = (rgb_t){ q, v, p }; break;
        case 2:  rgb = (rgb_t){ p, v, t }; break;
        case 3:  rgb = (rgb_t){ p, q, v }; break;
        case 4:  rgb = (rgb_t){ t, p, v }; break;
        default: rgb = (rgb_t){ v, p, q }; break;
    }

    return rgb;
}

hsv_t color_rgb_to_hsv(rgb_t rgb)
{
    hsv_t hsv = { .h = 0, .s = 0, .v = 0 };

    int32_t red   = rgb.r;
    int32_t green = rgb.g;
    int32_t blue  = rgb.b;

    int32_t max = (red > green) ? ((red > blue) ? red : blue) : ((green > blue) ? green : blue);
    int32_t min = (red < green) ? ((red < blue) ? red : blue) : ((green < blue) ? green : blue);
    int32_t delta = max - min;

    hsv.v = (uint8_t)((max * BRIGHTNESS_MAX) / RGB_MAX);

    if (max == 0)
    {
        return hsv;
    }

    hsv.s = (uint8_t)((delta * SATURATION_MAX) / max);

    if (delta == 0)
    {
        return hsv;
    }

    int32_t hue;

    if (max == red)
    {
        hue = (60 * (green - blue)) / delta;
    }
    else if (max == green)
    {
        hue = 120 + ((60 * (blue - red)) / delta);
    }
    else
    {
        hue = 240 + ((60 * (red - green)) / delta);
    }

    if (hue < 0)
    {
        hue += HUE_MAX;
    }

    if (hue >= HUE_MAX)
    {
        hue -= HUE_MAX;
    }

    hsv.h = (uint16_t)hue;

    return hsv;
}
