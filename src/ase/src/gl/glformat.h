#pragma once

#include "format.h"

#include "systemgl.h"

namespace ase
{
    inline GLenum formatToGl(Format format)
    {
        switch (format)
        {
            case FORMAT_SRGB:
                return GL_RGB;
            case FORMAT_SRGBA:
                return GL_RGBA;
            default:
                return 0;
        }
    }

    inline GLenum formatToGlInternal(Format format)
    {
        switch (format)
        {
            case FORMAT_SRGB:
                return GL_SRGB8;
            case FORMAT_SRGBA:
                return GL_SRGB8_ALPHA8;
            default:
                return 0;
        }
    }
}

