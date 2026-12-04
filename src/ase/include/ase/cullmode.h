#pragma once

namespace ase
{
    /**
     * @brief The faces a pipeline discards.
     *
     * A front face winds counterclockwise in window space.
     */
    enum class CullMode
    {
        None,
        Back,
        Front
    };
} // namespace ase
