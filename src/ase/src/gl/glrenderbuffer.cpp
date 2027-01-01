#include "glrenderbuffer.h"

#include "glrendercontext.h"
#include "dispatcher.h"
#include "glformat.h"
#include "glfunctions.h"

namespace ase
{

GlRenderbuffer::GlRenderbuffer(GlRenderContext& context, Vector2i size, Format format) :
    context_(context),
    format_(format),
    glObject_(0),
    size_(size)
{
    assert(formatToGlDepthAttachment(format) != 0);

}

GlRenderbuffer::~GlRenderbuffer()
{
    if (glObject_)
    {
        GLuint object = glObject_;
        glObject_ = 0;

        context_.dispatchBg([object](Dispatched, GlFunctions const& gl)
            {
                gl.glDeleteRenderbuffers(1, &object);
            });
    }
}

GLuint GlRenderbuffer::getGlObject() const
{
    return glObject_;
}

void GlRenderbuffer::makeCurrent(Dispatched&, GlFunctions const& gl)
{
    if (glObject_)
        return;

    gl.glGenRenderbuffers(1, &glObject_);
    gl.glBindRenderbuffer(GL_RENDERBUFFER, glObject_);

    gl.glRenderbufferStorage(
            GL_RENDERBUFFER,
            formatToGlInternal(format_),
            static_cast<GLsizei>(size_[0]),
            static_cast<GLsizei>(size_[1]));
}

Format GlRenderbuffer::getFormat() const
{
    return format_;
}

Vector2i GlRenderbuffer::getSize() const
{
    return size_;
}


} // namespace ase

