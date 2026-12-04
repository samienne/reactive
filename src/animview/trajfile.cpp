#include "trajfile.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace animview
{
    namespace
    {
        struct Header
        {
            int version = 0;
            std::optional<double> height;
            std::optional<double> mass;
            std::optional<double> dt;
            std::optional<int> dofs;
            std::optional<long> states;
            std::optional<bool> floating;
            double floor = 0.0;
            int boxCount = 0;
            std::vector<synthanim::Box> boxes;
            std::vector<std::string> columns;
        };

        // Where each row value goes: the time, or q or v of a dof.
        struct Column
        {
            enum Kind
            {
                Time,
                Q,
                V
            } kind = Time;
            int dof = 0;
        };

        // Parses one "# key ..." line; unknown keys are ignored.
        bool parseHeaderLine(
                std::string const& line,
                Header& header,
                std::string& error)
        {
            std::istringstream s(line.substr(1));
            std::string key;
            if (!(s >> key))
            {
                return true;
            }

            bool ok = true;
            if (key == "synthanim")
            {
                std::string word;
                ok = static_cast<bool>(s >> word >> header.version)
                    && word == "trajectory";
            }
            else if (key == "model")
            {
                std::string name;
                std::string heightKey;
                std::string massKey;
                double height = 0.0;
                double mass = 0.0;
                ok = static_cast<bool>(
                        s >> name >> heightKey >> height >> massKey >> mass)
                    && name == "makeHumanBiped"
                    && heightKey == "height"
                    && massKey == "mass"
                    && height > 0.0
                    && mass > 0.0;
                header.height = height;
                header.mass = mass;
            }
            else if (key == "root")
            {
                std::string root;
                ok = static_cast<bool>(s >> root)
                    && (root == "floating" || root == "pinned");
                header.floating = root == "floating";
            }
            else if (key == "dt")
            {
                double dt = 0.0;
                ok = static_cast<bool>(s >> dt) && dt > 0.0;
                header.dt = dt;
            }
            else if (key == "dofs")
            {
                int dofs = 0;
                ok = static_cast<bool>(s >> dofs)
                    && dofs > 0
                    && dofs <= synthanim::kMaxDof;
                header.dofs = dofs;
            }
            else if (key == "states")
            {
                long states = 0;
                ok = static_cast<bool>(s >> states) && states >= 0;
                header.states = states;
            }
            else if (key == "floor")
            {
                ok = static_cast<bool>(s >> header.floor);
            }
            else if (key == "boxes")
            {
                ok = static_cast<bool>(s >> header.boxCount)
                    && header.boxCount >= 0
                    && header.boxCount <= synthanim::kMaxBoxes;
            }
            else if (key == "columns")
            {
                std::string name;
                while (s >> name)
                {
                    header.columns.push_back(name);
                }
                ok = !header.columns.empty();
            }
            else if (key == "box")
            {
                synthanim::Box box{};
                ok = static_cast<bool>(s >> box.min.x >> box.min.y
                        >> box.max.x >> box.max.y)
                    && box.min.x < box.max.x
                    && box.min.y < box.max.y
                    && header.boxes.size() < synthanim::kMaxBoxes;
                header.boxes.push_back(box);
            }

            if (!ok)
            {
                error = "bad header line: " + line;
            }
            return ok;
        }

        std::string checkHeader(Header const& header)
        {
            if (header.version != 2)
            {
                return "not a synthanim trajectory version 2";
            }
            if (!header.height || !header.mass)
            {
                return "missing model line";
            }
            if (!header.dt)
            {
                return "missing dt";
            }
            if (!header.dofs)
            {
                return "missing dofs";
            }
            if (header.floating && !*header.floating)
            {
                return "pinned roots are not supported: the file has no pin";
            }
            if (header.boxCount != static_cast<int>(header.boxes.size()))
            {
                return "box count does not match the box lines";
            }
            if (header.columns.empty())
            {
                return "missing columns";
            }
            return {};
        }

        // The column names synthanimsearch writes for a floating root.
        std::vector<std::string> dofNames(synthanim::Model const& model)
        {
            std::vector<std::string> names = { "x", "y", "pitch" };
            for (int j = 0; j < model.jointCount; ++j)
            {
                names.push_back(model.joints[j].name);
            }
            return names;
        }

        std::string mapColumns(
                std::vector<std::string> const& names,
                synthanim::Model const& model,
                std::vector<Column>& columns)
        {
            std::vector<std::string> const dofs = dofNames(model);
            std::vector<std::pair<std::string, Column>> expected = {
                { "time", Column() },
            };
            for (int k = 0; k < static_cast<int>(dofs.size()); ++k)
            {
                expected.push_back({ "q." + dofs[k], { Column::Q, k } });
                expected.push_back({ "v." + dofs[k], { Column::V, k } });
            }

            std::vector<bool> seen(expected.size(), false);
            for (std::string const& name : names)
            {
                auto const at = std::find_if(
                        expected.begin(),
                        expected.end(),
                        [&name](auto const& e)
                        {
                            return e.first == name;
                        });
                if (at == expected.end())
                {
                    return "unknown column " + name;
                }
                size_t const index = at - expected.begin();
                if (seen[index])
                {
                    return "duplicate column " + name;
                }
                seen[index] = true;
                columns.push_back(at->second);
            }
            for (size_t i = 0; i < expected.size(); ++i)
            {
                if (!seen[i])
                {
                    return "missing column " + expected[i].first;
                }
            }
            return {};
        }

        std::optional<synthanim::State> parseRow(
                std::string const& line,
                std::vector<Column> const& columns)
        {
            std::istringstream s(line);
            synthanim::State state{};
            for (Column const& column : columns)
            {
                double value = 0.0;
                if (!(s >> value))
                {
                    return std::nullopt;
                }
                switch (column.kind)
                {
                case Column::Time:
                    state.time = value;
                    break;
                case Column::Q:
                    state.q[column.dof] = value;
                    break;
                case Column::V:
                    state.v[column.dof] = value;
                    break;
                }
            }
            std::string rest;
            if (s >> rest)
            {
                return std::nullopt;
            }
            return state;
        }

        bool isDtApart(
                std::vector<synthanim::State> const& states,
                double time,
                double dt)
        {
            if (states.empty())
            {
                return true;
            }
            double const expected = states.front().time
                + static_cast<double>(states.size()) * dt;
            return std::abs(time - expected) <= 1e-6 + 1e-3 * dt;
        }
    } // anonymous namespace

    std::optional<Trajectory> parseTrajectory(
            std::istream& in,
            std::string& error)
    {
        Header header;
        Trajectory trajectory;
        std::vector<Column> columns;
        bool headerDone = false;
        std::string line;
        int lineNumber = 0;
        while (std::getline(in, line))
        {
            ++lineNumber;
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            size_t const first = line.find_first_not_of(" \t");
            if (first == std::string::npos)
            {
                continue;
            }

            if (line[first] == '#')
            {
                if (headerDone)
                {
                    error = "header line after data at line "
                        + std::to_string(lineNumber);
                    return std::nullopt;
                }
                if (!parseHeaderLine(line.substr(first), header, error))
                {
                    return std::nullopt;
                }
                continue;
            }

            if (!headerDone)
            {
                error = checkHeader(header);
                if (!error.empty())
                {
                    return std::nullopt;
                }
                trajectory.model = synthanim::makeHumanBiped(
                        *header.height,
                        *header.mass);
                if (synthanim::dofCount(trajectory.model) != *header.dofs)
                {
                    error = "dofs do not match the model";
                    return std::nullopt;
                }
                error = mapColumns(header.columns, trajectory.model, columns);
                if (!error.empty())
                {
                    return std::nullopt;
                }
                headerDone = true;
            }

            auto state = parseRow(line, columns);
            if (!state)
            {
                error = "bad row at line " + std::to_string(lineNumber);
                return std::nullopt;
            }
            if (!trajectory.states.empty()
                    && state->time <= trajectory.states.back().time)
            {
                error = "time does not increase at line "
                    + std::to_string(lineNumber);
                return std::nullopt;
            }
            if (!isDtApart(trajectory.states, state->time, *header.dt))
            {
                error = "rows are not dt apart at line "
                    + std::to_string(lineNumber);
                return std::nullopt;
            }
            trajectory.states.push_back(*state);
        }

        if (!headerDone)
        {
            error = checkHeader(header);
            if (!error.empty())
            {
                return std::nullopt;
            }
        }
        if (trajectory.states.empty())
        {
            error = "no states";
            return std::nullopt;
        }
        if (header.states
                && *header.states
                    != static_cast<long>(trajectory.states.size()))
        {
            error = "state count does not match the header";
            return std::nullopt;
        }

        trajectory.terrain = synthanim::flatTerrain(header.floor);
        trajectory.terrain.boxCount = header.boxCount;
        for (int i = 0; i < header.boxCount; ++i)
        {
            trajectory.terrain.boxes[i] = header.boxes[i];
        }
        trajectory.dt = *header.dt;
        return trajectory;
    }

    std::optional<Trajectory> readTrajectory(
            std::string const& path,
            std::string& error)
    {
        std::ifstream in(path);
        if (!in)
        {
            error = "cannot open " + path;
            return std::nullopt;
        }
        return parseTrajectory(in, error);
    }
} // namespace animview
