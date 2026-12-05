#include "trajfile.h"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::string columnsLine()
    {
        synthanim::Model const model = synthanim::makeHumanBiped(1.75, 75);
        std::vector<std::string> names = { "x", "y", "pitch" };
        for (int j = 0; j < model.jointCount; ++j)
        {
            names.push_back(model.joints[j].name);
        }
        std::string line = "# columns time";
        for (char const* prefix : { " q.", " v." })
        {
            for (std::string const& name : names)
            {
                line += prefix + name;
            }
        }
        return line + "\n";
    }

    std::string const header =
        "# synthanim trajectory 3\n"
        "# model makeHumanBiped height 1.75 mass 75\n"
        "# root floating\n"
        "# dt 0.001\n"
        "# dofs 11\n"
        "# states 3\n"
        "# floor 0.5\n"
        "# boxes 1\n"
        "# box 1 0.5 2 0.7\n"
        + columnsLine();

    std::string row(double time, double x = 0.1)
    {
        std::ostringstream s;
        s << time << ' ' << x << " 0.9 0 0 0 0 0 0 0 0 0";
        for (int k = 0; k < 11; ++k)
        {
            s << ' ' << k;
        }
        s << '\n';
        return s.str();
    }

    std::string const rows = row(0.0) + row(0.001) + row(0.002, 0.3);

    std::string replace(
            std::string text,
            std::string const& from,
            std::string const& to)
    {
        auto const at = text.find(from);
        EXPECT_NE(at, std::string::npos) << from;
        return text.replace(at, from.size(), to);
    }

    std::string parseError(std::string const& text)
    {
        std::istringstream in(text);
        std::string error;
        auto const trajectory = animview::parseTrajectory(in, error);
        EXPECT_FALSE(trajectory);
        EXPECT_FALSE(error.empty());
        return error;
    }
} // anonymous namespace

TEST(AnimviewTrajFile, parsesHeaderAndRows)
{
    std::istringstream in(header + rows);
    std::string error;
    auto const trajectory = animview::parseTrajectory(in, error);
    ASSERT_TRUE(trajectory) << error;

    EXPECT_EQ(trajectory->dt, 0.001);
    ASSERT_EQ(trajectory->states.size(), 3u);
    EXPECT_EQ(trajectory->states[2].time, 0.002);
    EXPECT_EQ(trajectory->states[2].q[0], 0.3);
    EXPECT_EQ(trajectory->states[1].q[1], 0.9);
    EXPECT_EQ(trajectory->states[1].v[10], 10.0);
    EXPECT_EQ(trajectory->model.bodyCount, 9);
    EXPECT_EQ(
            trajectory->model.bones[0].length,
            synthanim::makeHumanBiped(1.75, 75).bones[0].length);
    EXPECT_EQ(trajectory->terrain.floorHeight, 0.5);
    ASSERT_EQ(trajectory->terrain.boxCount, 1);
    EXPECT_EQ(trajectory->terrain.boxes[0].min.x, 1.0);
    EXPECT_EQ(trajectory->terrain.boxes[0].max.y, 0.7);
}

TEST(AnimviewTrajFile, buildsModelOfHeaderHeight)
{
    std::istringstream in(
            replace(header, "height 1.75", "height 1.5") + rows);
    std::string error;
    auto const trajectory = animview::parseTrajectory(in, error);
    ASSERT_TRUE(trajectory) << error;
    EXPECT_EQ(
            trajectory->model.bones[1].length,
            synthanim::makeHumanBiped(1.5, 75).bones[1].length);
}

TEST(AnimviewTrajFile, acceptsCrLfAndBlankLines)
{
    std::string text = header + "\n" + rows;
    for (size_t at = text.find('\n'); at != std::string::npos;
            at = text.find('\n', at + 2))
    {
        text.insert(at, "\r");
    }
    std::istringstream in(text);
    std::string error;
    auto const trajectory = animview::parseTrajectory(in, error);
    ASSERT_TRUE(trajectory) << error;
    EXPECT_EQ(trajectory->states.size(), 3u);
}

TEST(AnimviewTrajFile, acceptsIndentedComments)
{
    std::istringstream in(header + "  # a note\n" + rows);
    std::string error;
    auto const trajectory = animview::parseTrajectory(in, error);
    ASSERT_TRUE(trajectory) << error;
    EXPECT_EQ(trajectory->states.size(), 3u);
}

TEST(AnimviewTrajFile, placesValuesByColumnName)
{
    std::string swapped = replace(header, "q.x q.y", "q.y q.x");
    swapped = replace(swapped, "v.x v.y v.pitch", "v.pitch v.y v.x");
    std::istringstream in(swapped + rows);
    std::string error;
    auto const trajectory = animview::parseTrajectory(in, error);
    ASSERT_TRUE(trajectory) << error;

    EXPECT_EQ(trajectory->states[2].q[0], 0.9);
    EXPECT_EQ(trajectory->states[2].q[1], 0.3);
    EXPECT_EQ(trajectory->states[2].v[0], 2.0);
    EXPECT_EQ(trajectory->states[2].v[1], 1.0);
    EXPECT_EQ(trajectory->states[2].v[2], 0.0);
}

TEST(AnimviewTrajFile, rejectsMalformedInput)
{
    parseError("");
    parseError(header);
    parseError(replace(header, "trajectory 3", "trajectory 2") + rows);
    parseError(replace(header, "makeHumanBiped", "makeArm") + rows);
    parseError(replace(header, "height 1.75", "height -1") + rows);
    parseError(replace(header, "# dt 0.001\n", "") + rows);
    parseError(replace(header, "dofs 11", "dofs 10") + rows);
    parseError(replace(header, "dofs 11", "dofs 99") + rows);
    parseError(replace(header, "states 3", "states 4") + rows);
    parseError(replace(header, "boxes 1", "boxes 2") + rows);
    parseError(replace(header, "box 1 0.5 2 0.7", "box 2 0.5 1 0.7") + rows);
    parseError(replace(header, "root floating", "root pinned") + rows);
    parseError(header + row(0.0) + "0.001 1 2 3\n" + row(0.002));
    parseError(header + row(0.0) + row(0.001) + "0.002 x\n");
    parseError(header + row(0.0) + replace(row(0.001), "\n", " 5\n")
            + row(0.002));
    parseError(header + row(0.0) + row(0.0) + row(0.002));
    parseError(header + row(0.0) + "# dt 0.002\n" + row(0.001) + row(0.002));
    parseError(header + row(0.0) + row(0.001) + row(0.0025));
    parseError(replace(header, "q.x", "q.nose") + rows);
    parseError(replace(header, "q.x", "q.y") + rows);
    parseError(replace(header, " v.x", "") + rows);
    parseError(replace(header, " v.x", " v.x v.x") + rows);
    parseError(replace(header, "# columns", "# notcolumns") + rows);
}

TEST(AnimviewTrajFile, reportsMissingFile)
{
    std::string error;
    EXPECT_FALSE(animview::readTrajectory("no/such/file.traj", error));
    EXPECT_NE(error.find("cannot open"), std::string::npos);
}
