#include "debugmarks.h"

#include "glue.h"

#include <cmath>

namespace animview
{
    namespace
    {
        ase::Vector3f const comColor(1.0f, 0.8f, 0.05f);
        ase::Vector3f const contactColor(0.1f, 0.9f, 0.2f);
        float const comWidth = 0.06f;
        float const plumbWidth = 0.012f;
        float const floorWidth = 0.07f;

        ase::Vector3f onFloor(
                std::vector<r3::Box> const& terrain,
                ase::Vector3f const& p)
        {
            return ase::Vector3f(p.x(), floorBelow(terrain, p), p.z());
        }

        r3::Mark point(
                ase::Vector3f const& at,
                float width,
                ase::Vector3f const& color)
        {
            r3::Mark mark;
            mark.kind = r3::Mark::Kind::Point;
            mark.a = at;
            mark.width = width;
            mark.color = color;
            return mark;
        }

        r3::Mark line(
                ase::Vector3f const& a,
                ase::Vector3f const& b,
                float width,
                ase::Vector3f const& color)
        {
            r3::Mark mark;
            mark.kind = r3::Mark::Kind::Line;
            mark.a = a;
            mark.b = b;
            mark.width = width;
            mark.color = color;
            return mark;
        }

        struct Sole
        {
            ase::Vector3f heel;
            ase::Vector3f toe;
        };

        Sole sole(r3::BoneShape const& shape, r3::BonePose const& pose)
        {
            return Sole{
                pose.origin + pose.rotation
                    * ase::Vector3f(0.0f, -0.5f * shape.startWidth, 0.0f),
                pose.origin + pose.rotation
                    * ase::Vector3f(
                            shape.length,
                            -0.5f * shape.endWidth,
                            0.0f),
            };
        }

        bool hasBone(
                r3::SkeletonShape const& shape,
                r3::Pose const& pose,
                int bone)
        {
            auto const i = static_cast<size_t>(bone);
            return i < shape.bones.size() && i < pose.bones.size();
        }

        // Heel, ball and toe tip: the ends of the rear foot's sole and the
        // front end of the toe's.
        std::vector<ase::Vector3f> solePoints(
                r3::SkeletonShape const& shape,
                r3::Pose const& pose,
                int foot,
                int toe)
        {
            if (!hasBone(shape, pose, foot))
            {
                return {};
            }
            Sole const rear = sole(shape.bones[foot], pose.bones[foot]);
            std::vector<ase::Vector3f> points = { rear.heel, rear.toe };
            if (hasBone(shape, pose, toe))
            {
                points.push_back(sole(shape.bones[toe], pose.bones[toe]).toe);
            }
            return points;
        }

        std::vector<ase::Vector3f> soleContacts(
                r3::SkeletonShape const& shape,
                r3::Pose const& pose,
                int side,
                std::vector<r3::Box> const& terrain,
                float tolerance)
        {
            std::vector<ase::Vector3f> contacts;
            for (ase::Vector3f const& p : solePoints(
                        shape,
                        pose,
                        side == 0 ? FootL : FootR,
                        side == 0 ? ToeL : ToeR))
            {
                if (p.y() <= floorBelow(terrain, p) + tolerance)
                {
                    contacts.push_back(p);
                }
            }
            return contacts;
        }
    } // anonymous namespace

    float floorBelow(
            std::vector<r3::Box> const& terrain,
            ase::Vector3f const& p)
    {
        float floor = 0.0f;
        for (r3::Box const& box : terrain)
        {
            ase::Vector3f const half = 0.5f * box.size;
            ase::Vector3f const d = p - box.center;
            float const top = box.center.y() + half.y();
            if (std::abs(d.x()) <= half.x()
                    && std::abs(d.z()) <= half.z()
                    && d.y() >= -half.y()
                    && top > floor)
            {
                floor = top;
            }
        }
        return floor;
    }

    std::vector<ase::Vector3f> footContacts(
            r3::SkeletonShape const& shape,
            r3::Pose const& pose,
            std::vector<r3::Box> const& terrain,
            float tolerance)
    {
        std::vector<ase::Vector3f> contacts;
        for (int side = 0; side < 2; ++side)
        {
            std::vector<ase::Vector3f> const one =
                soleContacts(shape, pose, side, terrain, tolerance);
            contacts.insert(contacts.end(), one.begin(), one.end());
        }
        return contacts;
    }

    std::vector<r3::Mark> debugMarks(
            r3::SkeletonShape const& shape,
            r3::Pose const& pose,
            ase::Vector3f const& com,
            std::vector<r3::Box> const& terrain)
    {
        ase::Vector3f const below = onFloor(terrain, com);
        std::vector<r3::Mark> marks = {
            point(com, comWidth, comColor),
            line(com, below, plumbWidth, comColor),
            point(below, floorWidth, comColor),
        };

        for (int side = 0; side < 2; ++side)
        {
            std::vector<ase::Vector3f> const contacts = soleContacts(
                    shape,
                    pose,
                    side,
                    terrain,
                    contactTolerance);
            for (ase::Vector3f const& p : contacts)
            {
                marks.push_back(point(
                            onFloor(terrain, p),
                            floorWidth,
                            contactColor));
            }
            if (contacts.size() >= 2)
            {
                marks.push_back(line(
                            onFloor(terrain, contacts.front()),
                            onFloor(terrain, contacts.back()),
                            plumbWidth,
                            contactColor));
            }
        }
        return marks;
    }
} // namespace animview
