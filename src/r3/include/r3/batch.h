#pragma once

#include "drawlist.h"
#include "material.h"
#include "mesh.h"
#include "provider.h"
#include "source.h"
#include "view.h"

#include <ase/vector.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace r3
{
    namespace detail
    {
        template <class Row, class Rule>
        class BatchProvider : public Provider
        {
        public:
            using Table = std::shared_ptr<std::vector<Row> const>;

            BatchProvider(
                    Source<Table> table,
                    Rule rule,
                    std::shared_ptr<Mesh const> mesh,
                    std::shared_ptr<Material const> material,
                    Source<Time> clock) :
                table_(std::move(table)),
                rule_(std::move(rule)),
                mesh_(std::move(mesh)),
                material_(std::move(material)),
                clock_(std::move(clock))
            {
            }

            void emit(
                    DrawList& list,
                    View const& view,
                    Time time) const override
            {
                Table const rows = table_.read(time);
                if (!rows)
                {
                    return;
                }

                Time const t = clock_.read(time);
                for (Row const& row : *rows)
                {
                    std::optional<ObjectData> object = rule_(row, t);
                    if (!object)
                    {
                        continue;
                    }

                    ase::Matrix4f const& model = object->model;
                    ase::Vector3f const position(
                            model(0, 3),
                            model(1, 3),
                            model(2, 3));

                    DrawItem item;
                    item.mesh = mesh_;
                    item.material = material_;
                    item.object = std::move(*object);
                    item.sortKey = (position - view.eye).norm();
                    list.add(std::move(item));
                }
            }

        private:
            Source<Table> table_;
            Rule rule_;
            std::shared_ptr<Mesh const> mesh_;
            std::shared_ptr<Material const> material_;
            Source<Time> clock_;
        };
    } // namespace detail

    /**
     * @brief A provider drawing one item of @p mesh and @p material per row
     * of the table @p table reads.
     *
     * @p rule is called as `rule(row, t)` with `t` what @p clock reads at
     * the frame time, and returns a `std::optional<ObjectData>`: the item's
     * values, or nothing to skip the row. It runs for every row on every
     * emit, on the thread that renders. An item's sort key is the distance
     * from the eye to its model's translation.
     */
    template <class Row, class Rule>
    std::shared_ptr<Provider const> batch(
            Source<std::shared_ptr<std::vector<Row> const>> table,
            Rule rule,
            std::shared_ptr<Mesh const> mesh,
            std::shared_ptr<Material const> material,
            Source<Time> clock)
    {
        return std::make_shared<detail::BatchProvider<Row, Rule>>(
                std::move(table),
                std::move(rule),
                std::move(mesh),
                std::move(material),
                std::move(clock));
    }

    /**
     * @brief batch() with the frame time as the clock.
     */
    template <class Row, class Rule>
    std::shared_ptr<Provider const> batch(
            Source<std::shared_ptr<std::vector<Row> const>> table,
            Rule rule,
            std::shared_ptr<Mesh const> mesh,
            std::shared_ptr<Material const> material)
    {
        return batch(
                std::move(table),
                std::move(rule),
                std::move(mesh),
                std::move(material),
                map([](Time time) { return time; }));
    }
} // namespace r3
