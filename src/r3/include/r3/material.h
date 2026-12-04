#pragma once

#include "r3visibility.h"

#include <ase/cullmode.h>

#include <memory>
#include <string>

namespace r3
{
    /**
     * @brief The shaders and fixed state a draw item is drawn with.
     *
     * Both sources are GLSL 3.30 bodies; the vertex body defines
     * `void vertexMain()`, which the renderer's `main` calls, and the
     * fragment body defines `main`. The renderer puts in front of each the
     * `#version` line and two values from uniform blocks:
     *
     * - `frame`: `mat4 viewProjection`, `vec4 eye`, `vec4 lightDirection`
     *   (towards the light), `vec4 lightColor`, `vec4 ambient` and `vec4 fog`
     *   (colour, then the distance where the fog is complete);
     * - `item`: `mat4 model`, `mat4 normalMatrix`, `vec4 color` and
     *   `vec4 params`, from the item's ObjectData;
     *
     * and the function `vec3 applyFog(vec3 color, float distance)`. Colours
     * are linear. A blended material outputs premultiplied colour and draws
     * after the opaque ones without writing depth.
     *
     * Items that share a mesh and a material are drawn instanced: `item` is
     * a macro for this instance's element of a uniform array, so a body must
     * not use `item` as a name of its own, nor `r3Items` or `r3Instance`.
     */
    class R3_EXPORT Material
    {
    public:
        Material(
                std::string vertexSource,
                std::string fragmentSource,
                ase::CullMode cullMode,
                bool blended = false);

        std::string const& getVertexSource() const;
        std::string const& getFragmentSource() const;
        ase::CullMode getCullMode() const;
        bool isBlended() const;

    private:
        std::string vertexSource_;
        std::string fragmentSource_;
        ase::CullMode cullMode_;
        bool blended_;
    };

    /**
     * @brief Flat ObjectData::color lit by the frame's light and ambient.
     *
     * Reads `position` and `normal`; culls back faces. Returns the same
     * instance on every call.
     */
    R3_EXPORT std::shared_ptr<Material const> litMaterial();

    /**
     * @brief Flat ObjectData::color without light, faded by the fog.
     *
     * Reads `position` and `normal`; culls back faces. Returns the same
     * instance on every call.
     */
    R3_EXPORT std::shared_ptr<Material const> unlitMaterial();

    /**
     * @brief litMaterial() for boneMesh(), with y and z scaled from 1 at
     * x = 0 to `params.x` at x = 1.
     *
     * Normals follow the taper. Returns the same instance on every call.
     */
    R3_EXPORT std::shared_ptr<Material const> boneMaterial();

    /**
     * @brief boneMaterial() blended at the opacity `color.a`, for faint
     * bones.
     *
     * It draws after the opaque materials and writes no depth, so opaque
     * surfaces in front hide it and it hides nothing. Back faces are culled
     * so each bone adds once. Returns the same instance on every call.
     */
    R3_EXPORT std::shared_ptr<Material const> ghostMaterial();

    /**
     * @brief A lit surface of ObjectData::color with grid lines along world
     * x and z.
     *
     * The lines are of colour `params.rgb` every `params.w` units and fade
     * with distance. Reads `position` and `normal`. Returns the same
     * instance on every call.
     */
    R3_EXPORT std::shared_ptr<Material const> gridMaterial();
} // namespace r3
