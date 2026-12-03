#pragma once

#include "usage.h"

#include "asevisibility.h"

#include "systemgl.h"

#include <btl/uniqueid.h>

#include <optional>
#include <cstring>

namespace ase
{
    class GlPlatform;
    class GlRenderContext;
    struct Dispatched;
    struct GlFunctions;

    class ASE_EXPORT GlBuffer
    {
    public:
        GlBuffer(GlRenderContext& context, GLenum bufferType);
        ~GlBuffer();

        void setData(Dispatched, GlFunctions const& gl, void const* data,
                size_t len, Usage usage);
        GLuint getBuffer() const;

        /** @brief The id of the current GL object, if there is one. */
        std::optional<btl::UniqueId> getGlObjectId() const;

        GLenum getBufferType() const;

    private:
        void destroy();

    private:
        friend class GlRenderContext;

        GlRenderContext& context_;
        GLenum bufferType_;
        GLuint buffer_;
        std::optional<btl::UniqueId> id_;
    };
}

