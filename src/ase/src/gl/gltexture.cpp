#include "gltexture.h"

#include "glrendercontext.h"
#include "glplatform.h"
#include "glformat.h"
#include "glfunctions.h"

#include "format.h"
#include "buffer.h"

#include "debug.h"

namespace ase
{

GlTexture::GlTexture(GlRenderContext& context, Vector2i size, Format format) :
    context_(context),
    size_(size),
    texture_(0),
    id_(),
    format_(format)
{
}

void GlTexture::allocate(Dispatched, GlFunctions const& /*gl*/)
{
    if (texture_)
        return;

    glGenTextures(1, &texture_);
    id_ = btl::makeUniqueId();
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, formatToGlInternal(format_),
            static_cast<GLsizei>(size_[0]), static_cast<GLsizei>(size_[1]),
            0, formatToGl(format_), formatToGlType(format_), nullptr);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
}

GlTexture::~GlTexture()
{
    destroy();
}

void GlTexture::setData(Dispatched, GlFunctions const& /*gl*/,
        Vector2i const& size, Format format, Buffer const& buffer)
{
    if (buffer.data()
            && size[0] * size[1] * getBytes(format) > (long)buffer.getSize())
        throw std::runtime_error("GlTexture buffer size is too small.");

    assert(size == size_);
    assert(format_ == format);

    if (!texture_)
    {
        glGenTextures(1, &texture_);
        id_ = btl::makeUniqueId();
    }

    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, formatToGlInternal(format),
            static_cast<GLsizei>(size[0]), static_cast<GLsizei>(size[1]),
            0, formatToGl(format), formatToGlType(format), buffer.data());

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);

    DBG("Loaded texture data %1", texture_);
}

void GlTexture::setSubData(Dispatched d, GlFunctions const& gl,
        Vector2i const& offset, Vector2i const& size, Buffer const& buffer)
{
    if (size[0] * size[1] * getBytes(format_) > (long)buffer.getSize())
        throw std::runtime_error("GlTexture buffer size is too small.");

    assert(offset[0] >= 0 && offset[1] >= 0);
    assert(offset[0] + size[0] <= size_[0]);
    assert(offset[1] + size[1] <= size_[1]);

    allocate(d, gl);

    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexSubImage2D(GL_TEXTURE_2D, 0,
            static_cast<GLint>(offset[0]), static_cast<GLint>(offset[1]),
            static_cast<GLsizei>(size[0]), static_cast<GLsizei>(size[1]),
            formatToGl(format_), formatToGlType(format_), buffer.data());
}

GLuint GlTexture::getGlObject() const
{
    return texture_;
}

std::optional<btl::UniqueId> GlTexture::getGlObjectId() const
{
    return id_;
}

void GlTexture::setSize(Vector2i size)
{
    size_ = size;
}

void GlTexture::setFormat(Format format)
{
    format_ = format;
}

Vector2i GlTexture::getSize() const
{
    return size_;
}

Format GlTexture::getFormat() const
{
    return format_;
}

void GlTexture::destroy()
{
    if (texture_)
    {
        GLuint texture = texture_;
        texture_ = 0;
        id_.reset();

        context_.dispatchBg([texture](Dispatched, GlFunctions const&)
            {
                glDeleteTextures(1, &texture);
                DBG("Texture %1 deleted", texture);
            });
    }
}

} // namespace

