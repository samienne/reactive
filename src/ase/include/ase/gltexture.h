#pragma once

#include "textureimpl.h"
#include "vector.h"
#include "format.h"

#include "asevisibility.h"

#include "systemgl.h"

#include <btl/uniqueid.h>

#include <optional>

namespace ase
{
    class GlPlatform;
    class GlRenderContext;
    class Buffer;
    struct Dispatched;
    struct GlFunctions;

    class ASE_EXPORT GlTexture : public TextureImpl
    {
    public:
        GlTexture(GlRenderContext& context, Vector2i size, Format format);
        GlTexture(GlTexture const& other) = delete;
        GlTexture(GlTexture&& other) = delete;
        ~GlTexture();

        GlTexture& operator=(GlTexture const& other) = delete;
        GlTexture& operator=(GlTexture&& other) = delete;

        void setData(Dispatched, GlFunctions const& gl, Vector2i const& size,
                Format format,
                Buffer const& buffer);

        void setSubData(Dispatched, GlFunctions const& gl,
                Vector2i const& offset,
                Vector2i const& size,
                Buffer const& buffer);

        /** @brief Give the texture empty storage of its size and format, so it
         * can back a framebuffer attachment without a data upload. Idempotent. */
        void allocate(Dispatched, GlFunctions const& gl);

        GLuint getGlObject() const;

        /** @brief The id of the current GL object, if there is one. */
        std::optional<btl::UniqueId> getGlObjectId() const;

        // From TextureImpl
        void setSize(Vector2i size) override;
        void setFormat(Format format) override;
        Vector2i getSize() const override;
        Format getFormat() const override;

    private:
        void destroy();

    private:
        friend class GlRenderContext;
        friend class GlFramebuffer;
        GlRenderContext& context_;
        Vector2i size_;
        GLuint texture_;
        std::optional<btl::UniqueId> id_;
        Format format_;
    };
}

