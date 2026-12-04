#include "r3/material.h"

#include <utility>

namespace r3
{

namespace
{
    char const* const surfaceVertexSource =
        "in vec3 position;\n"
        "in vec3 normal;\n"
        "out vec3 vWorld;\n"
        "out vec3 vNormal;\n"
        "void vertexMain()\n"
        "{\n"
        "    vec4 world = item.model * vec4(position, 1.0);\n"
        "    vWorld = world.xyz;\n"
        "    vNormal = mat3(item.normalMatrix) * normal;\n"
        "    gl_Position = frame.viewProjection * world;\n"
        "}\n";

    // The side normals are the gradients of the tapered faces before the
    // model transform; the end faces keep their x normals.
    char const* const boneVertexSource =
        "in vec3 position;\n"
        "in vec3 normal;\n"
        "out vec3 vWorld;\n"
        "out vec3 vNormal;\n"
        "void vertexMain()\n"
        "{\n"
        "    float r = item.params.x;\n"
        "    float s = mix(1.0, r, position.x);\n"
        "    vec3 p = vec3(position.x, position.yz * s);\n"
        "    float slope = dot(normal.yz, position.yz) * (r - 1.0);\n"
        "    vec3 n = vec3(normal.x - slope, normal.yz);\n"
        "    vec4 world = item.model * vec4(p, 1.0);\n"
        "    vWorld = world.xyz;\n"
        "    vNormal = mat3(item.normalMatrix) * n;\n"
        "    gl_Position = frame.viewProjection * world;\n"
        "}\n";

    char const* const litFragmentSource =
        "in vec3 vWorld;\n"
        "in vec3 vNormal;\n"
        "out vec4 result;\n"
        "void main()\n"
        "{\n"
        "    vec3 n = normalize(vNormal);\n"
        "    float diffuse = max(dot(n, frame.lightDirection.xyz), 0.0);\n"
        "    float sky = 0.6 + 0.4 * n.y;\n"
        "    vec3 light = frame.ambient.rgb * sky\n"
        "        + frame.lightColor.rgb * diffuse;\n"
        "    float distance = length(frame.eye.xyz - vWorld);\n"
        "    result = vec4(applyFog(item.color.rgb * light, distance), 1.0);\n"
        "}\n";

    char const* const unlitFragmentSource =
        "in vec3 vWorld;\n"
        "out vec4 result;\n"
        "void main()\n"
        "{\n"
        "    float distance = length(frame.eye.xyz - vWorld);\n"
        "    result = vec4(applyFog(item.color.rgb, distance), 1.0);\n"
        "}\n";

    char const* const ghostFragmentSource =
        "in vec3 vWorld;\n"
        "in vec3 vNormal;\n"
        "out vec4 result;\n"
        "void main()\n"
        "{\n"
        "    vec3 n = normalize(vNormal);\n"
        "    float diffuse = max(dot(n, frame.lightDirection.xyz), 0.0);\n"
        "    float sky = 0.6 + 0.4 * n.y;\n"
        "    vec3 light = frame.ambient.rgb * sky\n"
        "        + frame.lightColor.rgb * diffuse;\n"
        "    float distance = length(frame.eye.xyz - vWorld);\n"
        "    vec3 lit = applyFog(item.color.rgb * light, distance);\n"
        "    result = vec4(lit * item.color.a, item.color.a);\n"
        "}\n";

    char const* const gridFragmentSource =
        "in vec3 vWorld;\n"
        "in vec3 vNormal;\n"
        "out vec4 result;\n"
        "void main()\n"
        "{\n"
        "    vec2 coord = vWorld.xz / max(item.params.w, 1e-4);\n"
        "    vec2 width = max(fwidth(coord), vec2(1e-5));\n"
        "    vec2 grid = abs(fract(coord - 0.5) - 0.5) / width;\n"
        "    float line = 1.0 - min(min(grid.x, grid.y), 1.0);\n"
        "    float distance = length(frame.eye.xyz - vWorld);\n"
        "    line *= 1.0 - smoothstep(0.2, 0.6, max(width.x, width.y));\n"
        "    line *= 1.0 - smoothstep(0.2, 0.7, distance / frame.fog.w);\n"
        "    vec3 base = mix(item.color.rgb, item.params.rgb, line);\n"
        "    vec3 n = normalize(vNormal);\n"
        "    float diffuse = max(dot(n, frame.lightDirection.xyz), 0.0);\n"
        "    vec3 light = frame.ambient.rgb + frame.lightColor.rgb * diffuse;\n"
        "    result = vec4(applyFog(base * light, distance), 1.0);\n"
        "}\n";
} // anonymous namespace

Material::Material(
        std::string vertexSource,
        std::string fragmentSource,
        ase::CullMode cullMode,
        bool blended) :
    vertexSource_(std::move(vertexSource)),
    fragmentSource_(std::move(fragmentSource)),
    cullMode_(cullMode),
    blended_(blended)
{
}

std::string const& Material::getVertexSource() const
{
    return vertexSource_;
}

std::string const& Material::getFragmentSource() const
{
    return fragmentSource_;
}

ase::CullMode Material::getCullMode() const
{
    return cullMode_;
}

bool Material::isBlended() const
{
    return blended_;
}

std::shared_ptr<Material const> litMaterial()
{
    static std::shared_ptr<Material const> const material =
        std::make_shared<Material const>(
                surfaceVertexSource,
                litFragmentSource,
                ase::CullMode::Back);
    return material;
}

std::shared_ptr<Material const> unlitMaterial()
{
    static std::shared_ptr<Material const> const material =
        std::make_shared<Material const>(
                surfaceVertexSource,
                unlitFragmentSource,
                ase::CullMode::Back);
    return material;
}

std::shared_ptr<Material const> boneMaterial()
{
    static std::shared_ptr<Material const> const material =
        std::make_shared<Material const>(
                boneVertexSource,
                litFragmentSource,
                ase::CullMode::Back);
    return material;
}

std::shared_ptr<Material const> ghostMaterial()
{
    static std::shared_ptr<Material const> const material =
        std::make_shared<Material const>(
                boneVertexSource,
                ghostFragmentSource,
                ase::CullMode::Back,
                true);
    return material;
}

std::shared_ptr<Material const> gridMaterial()
{
    static std::shared_ptr<Material const> const material =
        std::make_shared<Material const>(
                surfaceVertexSource,
                gridFragmentSource,
                ase::CullMode::None);
    return material;
}

} // namespace r3
