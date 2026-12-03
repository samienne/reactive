#pragma once

#include "programimpl.h"

#include "asevisibility.h"

#include "systemgl.h"

#include <btl/uniqueid.h>

#include <optional>
#include <string>
#include <unordered_map>

namespace ase
{
    class GlRenderContext;
    class GlVertexShader;
    class GlFragmentShader;
    class GlPlatform;
    struct GlFunctions;

    class ASE_EXPORT GlProgram : public ProgramImpl
    {
    public:
        GlProgram(GlRenderContext& context, GlVertexShader const& vertexShader,
                GlFragmentShader const& fragmentShader);
        ~GlProgram();

        GlProgram(GlProgram const&) = delete;
        GlProgram(GlProgram&&) = delete;

        GlProgram& operator=(GlProgram const&) = delete;
        GlProgram& operator=(GlProgram&&) = delete;

        GLuint getGlObject() const;

        /** @brief The id of the current GL object, if there is one. */
        std::optional<btl::UniqueId> getGlObjectId() const;

        virtual int getUniformLocation(std::string const& name) const;
        virtual int getAttribLocation(std::string const& name) const;

    private:
        void destroy();
        void programIntrospection(GlFunctions const& gl);

    private:
        friend class GlRenderContext;
        GlRenderContext& context_;
        GLuint program_;
        std::optional<btl::UniqueId> id_;
        std::unordered_map<std::string, int> uniformLocations_;
        std::unordered_map<std::string, int> attribLocations_;
    };
}

