#include <synthanim/cost.h>
#include <synthanim/dynamics.h>
#include <synthanim/episode.h>
#include <synthanim/model.h>
#include <synthanim/rolloutlog.h>
#include <synthanim/sampler.h>
#include <synthanim/search.h>
#include <synthanim/stability.h>
#include <synthanim/state.h>
#include <synthanim/terrain.h>
#include <synthanim/valuenet.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace synthanim;

namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr double kHeight = 1.75;
    constexpr double kMass = 75.0;

    struct Options
    {
        std::string task = "stand";
        int threads = int(std::max(1u, std::thread::hardware_concurrency()));
        uint64_t seed = 1;
        int seeds = 1;
        double duration = 0.0;
        double effort = kDefaultEffort;
        bool push = false;
        Push pushSpec{};
        Conditions conditions;
        double curb = 0.0;
        bool close = true;
        int samples = 0;
        int iterations = 16;
        double sigma = 0.1;
        std::vector<double> sigmaScales;
        int horizonKnots = 0;
        std::vector<std::pair<std::string, double>> weights;
        std::string logPath;
        std::string outPath;
        std::string recordPath;
        std::string valuePath;
        std::string episodePath;
        std::string relabelPath;
        int outStride = 1;
        bool dropRollouts = false;
        bool bench = false;
        bool quiet = false;
    };

    constexpr double kBumpForce = 50.0;
    constexpr double kBumpTime = 0.5;

    bool parseSeed(char const* text, uint64_t& seed)
    {
        char* end = nullptr;
        errno = 0;
        unsigned long long const value = std::strtoull(text, &end, 10);
        if (!std::isdigit(static_cast<unsigned char>(text[0]))
            || *end != '\0' || errno == ERANGE)
        {
            return false;
        }
        seed = value;
        return true;
    }

    void printUsage()
    {
        std::printf(
            "usage: synthanimsearch [--task stand|step] [--threads N]\n"
            "         [--seed S] [--seeds N] [--samples N] [--iterations N]\n"
            "         [--sigma R] [--sigma-scales A,B,...] [--horizon K]\n"
            "         [--duration T] [--no-close] [--effort E]\n"
            "         [--push T,DURATION,FX[,BODY]] [--curb H]\n"
            "         [--reaction-delay D] [--motor-noise S] [--noise-seed S]\n"
            "         [--robust K] [--robust-mode mean|worst]\n"
            "         [--weight TERM=V]\n"
            "         [--log FILE] [--out FILE] [--out-stride K]\n"
            "         [--record FILE] [--quiet]\n"
            "         [--value NET --episode FILE [--out-stride K]]\n"
            "         [--relabel OUT --episode FILE [--drop-rollouts]]\n"
            "         [--bench]\n");
    }

    bool parseOptions(int argc, char** argv, Options& options)
    {
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            bool const hasValue = i + 1 < argc;
            if (arg == "--bench")
            {
                options.bench = true;
            }
            else if (arg == "--quiet")
            {
                options.quiet = true;
            }
            else if (arg == "--no-close")
            {
                options.close = false;
            }
            else if (arg == "--drop-rollouts")
            {
                options.dropRollouts = true;
            }
            else if (!hasValue)
            {
                return false;
            }
            else if (arg == "--task")
            {
                options.task = argv[++i];
            }
            else if (arg == "--threads")
            {
                options.threads = std::max(1, std::atoi(argv[++i]));
            }
            else if (arg == "--seed")
            {
                if (!parseSeed(argv[++i], options.seed))
                {
                    return false;
                }
            }
            else if (arg == "--seeds")
            {
                options.seeds = std::max(1, std::atoi(argv[++i]));
            }
            else if (arg == "--duration")
            {
                options.duration = std::atof(argv[++i]);
                if (!(options.duration > 0.0))
                {
                    return false;
                }
            }
            else if (arg == "--effort")
            {
                options.effort = std::atof(argv[++i]);
                if (!(options.effort >= 0.0 && options.effort <= 1.0))
                {
                    return false;
                }
            }
            else if (arg == "--push")
            {
                std::stringstream list(argv[++i]);
                std::string item;
                std::vector<double> values;
                while (std::getline(list, item, ','))
                {
                    values.push_back(std::atof(item.c_str()));
                }
                if (values.size() < 3 || values.size() > 4 || values[1] <= 0.0)
                {
                    return false;
                }
                options.push = true;
                options.pushSpec.startTime = values[0];
                options.pushSpec.duration = values[1];
                options.pushSpec.force = { values[2], 0.0 };
                options.pushSpec.body = values.size() > 3 ? int(values[3]) : 0;
            }
            else if (arg == "--reaction-delay")
            {
                options.conditions.reactionDelay = std::atof(argv[++i]);
                if (!(options.conditions.reactionDelay >= 0.0))
                {
                    return false;
                }
            }
            else if (arg == "--motor-noise")
            {
                options.conditions.motorNoise.scale = std::atof(argv[++i]);
                if (!(options.conditions.motorNoise.scale >= 0.0))
                {
                    return false;
                }
            }
            else if (arg == "--noise-seed")
            {
                if (!parseSeed(argv[++i], options.conditions.noiseSeed))
                {
                    return false;
                }
            }
            else if (arg == "--robust")
            {
                options.conditions.robustSamples = std::atoi(argv[++i]);
                if (options.conditions.robustSamples < 1)
                {
                    return false;
                }
            }
            else if (arg == "--robust-mode")
            {
                std::string const mode = argv[++i];
                if (mode == "mean")
                {
                    options.conditions.robustMode = RobustMode::Mean;
                }
                else if (mode == "worst")
                {
                    options.conditions.robustMode = RobustMode::Worst;
                }
                else
                {
                    return false;
                }
            }
            else if (arg == "--curb")
            {
                options.curb = std::atof(argv[++i]);
            }
            else if (arg == "--samples")
            {
                options.samples = std::max(1, std::atoi(argv[++i]));
            }
            else if (arg == "--iterations")
            {
                options.iterations = std::max(1, std::atoi(argv[++i]));
            }
            else if (arg == "--sigma")
            {
                options.sigma = std::atof(argv[++i]);
            }
            else if (arg == "--sigma-scales")
            {
                std::stringstream list(argv[++i]);
                std::string item;
                while (std::getline(list, item, ','))
                {
                    options.sigmaScales.push_back(std::atof(item.c_str()));
                }
                if (options.sigmaScales.empty()
                    || int(options.sigmaScales.size()) > kMaxSigmaScales)
                {
                    return false;
                }
            }
            else if (arg == "--horizon")
            {
                options.horizonKnots = std::atoi(argv[++i]);
                if (options.horizonKnots < 2
                    || options.horizonKnots > kMaxKnots)
                {
                    return false;
                }
            }
            else if (arg == "--weight")
            {
                std::string const term = argv[++i];
                std::size_t const equals = term.find('=');
                if (equals == std::string::npos)
                {
                    return false;
                }
                options.weights.emplace_back(term.substr(0, equals),
                    std::atof(term.c_str() + equals + 1));
            }
            else if (arg == "--log")
            {
                options.logPath = argv[++i];
            }
            else if (arg == "--out")
            {
                options.outPath = argv[++i];
            }
            else if (arg == "--record")
            {
                options.recordPath = argv[++i];
            }
            else if (arg == "--value")
            {
                options.valuePath = argv[++i];
            }
            else if (arg == "--episode")
            {
                options.episodePath = argv[++i];
            }
            else if (arg == "--relabel")
            {
                options.relabelPath = argv[++i];
            }
            else if (arg == "--out-stride")
            {
                options.outStride = std::max(1, std::atoi(argv[++i]));
            }
            else
            {
                return false;
            }
        }
        if (!options.recordPath.empty() && options.seeds > 1)
        {
            return false;
        }
        bool const readsEpisode =
            !options.valuePath.empty() || !options.relabelPath.empty();
        if (readsEpisode == options.episodePath.empty()
            || (!options.valuePath.empty() && !options.relabelPath.empty())
            || (options.dropRollouts && options.relabelPath.empty()))
        {
            return false;
        }
        return options.task == "stand" || options.task == "step";
    }

    double* findWeight(CostWeights& weights, std::string const& name)
    {
        std::pair<char const*, double*> const table[] = {
            { "comHeight", &weights.comHeight },
            { "upright", &weights.upright },
            { "headSteady", &weights.headSteady },
            { "comOverSupport", &weights.comOverSupport },
            { "comVelocity", &weights.comVelocity },
            { "effort", &weights.effort },
            { "smoothness", &weights.smoothness },
            { "slip", &weights.slip },
            { "restPose", &weights.restPose },
            { "footGoal", &weights.footGoal },
            { "closeGoal", &weights.closeGoal },
            { "stanceFlat", &weights.stanceFlat },
            { "stanceMotion", &weights.stanceMotion },
            { "torqueRate", &weights.torqueRate },
            { "fall", &weights.fall },
            { "settle", &weights.settle },
            { "goalLinear", &weights.goalLinear },
            { "stabilityMargin", &weights.stabilityMargin },
            { "contactMargin", &weights.contactMargin },
        };
        for (auto const& entry : table)
        {
            if (name == entry.first)
            {
                return entry.second;
            }
        }
        return nullptr;
    }

    Terrain curbTerrain(Model const& model, double height)
    {
        Terrain terrain = flatTerrain();
        State const rest = restState(model, terrain);
        double const middle = 0.5
            * (pointPosition(model,
                   rest,
                   model.contacts[footContact(0, kHeelContact)])
                      .x
                + pointPosition(model,
                    rest,
                    model.contacts[footContact(0, kToeTipContact)])
                      .x);
        terrain.boxCount = 1;
        if (height > 0.0)
        {
            terrain.boxes[0] = { { middle, -1.0 }, { middle + 2.0, height } };
        }
        else
        {
            terrain.boxes[0] = { { middle - 2.0, -1.0 }, { middle, -height } };
        }
        return terrain;
    }

    State settledStart(Model const& model, Terrain const& terrain)
    {
        State state = restState(model, terrain);
        Controls const controls = restControls(model);
        for (int i = 0; i < 500; ++i)
            state = step(model, terrain, state, controls, 0.001);
        state.time = 0.0;
        return state;
    }

    int runBench(Model const& model, Terrain const& terrain)
    {
        State state = settledStart(model, terrain);
        Controls const controls = restControls(model);
        StepInfo info;
        int const steps = 1000000;
        auto const start = Clock::now();
        for (int i = 0; i < steps; ++i)
            state = step(model, terrain, state, controls, 0.001, &info);
        double const seconds =
            std::chrono::duration<double>(Clock::now() - start).count();
        std::printf("bench: %d steps in %.3f s, %.0f steps/s on one core "
                    "(pelvis y %.4f)\n",
            steps,
            seconds,
            steps / seconds,
            state.q[1]);
        return 0;
    }

    void printIteration(IterationReport const& report)
    {
        std::printf("w%2d it%2d cost %10.4f |",
            report.window,
            report.iteration,
            report.bestCost);
        for (std::size_t t = 0; t < kTermCount; ++t)
        {
            double const value = report.bestTerms.value[t];
            if (value != 0.0)
                std::printf(" %s %.4g", termName(Term(t)), value);
        }
        std::printf(" | %.1f ms\n", report.milliseconds);
    }

    void writeTrajectoryHeader(std::ostream& out,
        Model const& model,
        Terrain const& terrain,
        double dt,
        std::size_t count)
    {
        bool const floating = model.root == RootType::Floating;
        out << "# synthanim trajectory 3\n"
            << "# model makeHumanBiped height " << kHeight << " mass " << kMass
            << "\n"
            << "# root " << (floating ? "floating" : "pinned") << "\n"
            << "# gravity " << model.gravity << "\n"
            << "# dt " << dt << "\n"
            << "# dofs " << dofCount(model) << "\n"
            << "# states " << count << "\n";

        out << "# bodies";
        for (int b = 0; b < model.bodyCount; ++b)
            out << ' ' << model.bones[b].name;
        out << "\n# joints";
        for (int j = 0; j < model.jointCount; ++j)
            out << ' ' << model.joints[j].name;
        out << "\n";

        out << "# floor " << terrain.floorHeight << "\n"
            << "# boxes " << terrain.boxCount << "\n";
        for (int i = 0; i < terrain.boxCount; ++i)
        {
            Box const& box = terrain.boxes[i];
            out << "# box " << box.min.x << ' ' << box.min.y;
            out << ' ' << box.max.x << ' ' << box.max.y << "\n";
        }
        ContactParams const& contact = model.contact;
        out << "# contact kn " << contact.kn << " cn " << contact.cn << " mu "
            << contact.mu << " slip " << contact.slipVelocity << "\n"
            << "# limits stiffness " << model.limits.stiffness << " damping "
            << model.limits.damping << "\n";

        std::vector<std::string> coordinates;
        if (floating)
        {
            coordinates.push_back("x");
            coordinates.push_back("y");
        }
        coordinates.push_back("pitch");
        for (int j = 0; j < model.jointCount; ++j)
            coordinates.push_back(model.joints[j].name);

        out << "# columns time";
        for (std::string const& name : coordinates)
            out << " q." << name;
        for (std::string const& name : coordinates)
            out << " v." << name;
        out << "\n";
    }

    bool writeTrajectory(std::string const& path,
        Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        double dt,
        int stride)
    {
        std::ofstream out(path);
        if (!out)
            return false;

        int const n = dofCount(model);
        std::size_t const count = (states.size() + stride - 1) / stride;
        writeTrajectoryHeader(out, model, terrain, dt * stride, count);
        out.precision(17);
        for (std::size_t i = 0; i < states.size(); i += stride)
        {
            State const& state = states[i];
            out << state.time;
            for (int k = 0; k < n; ++k)
                out << ' ' << state.q[k];
            for (int k = 0; k < n; ++k)
                out << ' ' << state.v[k];
            out << '\n';
        }
        return bool(out);
    }

    void printBump(char const* name, BumpResult const& bump)
    {
        std::printf("bump %s: fell %s; deviation initial %.4f peak %.4f "
                    "residual %.4f m; growth %.2f\n",
            name,
            bump.fell ? "yes" : "no",
            bump.initial,
            bump.peak,
            bump.residual,
            bump.initial > 0.0 ? bump.peak / bump.initial : 0.0);
    }

    void printStability(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        double dt,
        Conditions const& conditions,
        double quietTime)
    {
        double knee = 0.0;
        int count = 0;
        int const rootDofs = model.root == RootType::Floating ? 3 : 1;
        for (State const& state : states)
        {
            if (state.time >= quietTime)
            {
                knee += state.q[rootDofs + 1];
                ++count;
            }
        }
        std::printf("\nstability: recovered %s; min margin %.4f m from "
                    "%.2f s; mean kneeL %.4f rad\n",
            hasRecovered(model, terrain, states) ? "yes" : "no",
            minStabilityMargin(model, terrain, states, quietTime),
            quietTime,
            count > 0 ? knee / count : 0.0);
        Push const forward{ 0, { kBumpForce, 0.0 }, kBumpTime, 0.1 };
        Push const backward{ 0, { -kBumpForce, 0.0 }, kBumpTime, 0.1 };
        printBump("fwd",
            bumpTest(model,
                terrain,
                states,
                controls,
                dt,
                forward,
                1.0,
                conditions));
        printBump("back",
            bumpTest(model,
                terrain,
                states,
                controls,
                dt,
                backward,
                1.0,
                conditions));
    }

    void printSummary(Model const& model,
        Terrain const& terrain,
        Goal const& goal,
        std::vector<State> const& states)
    {
        bool fell = false;
        double minPelvis = 1e9;
        double maxPitch = 0.0;
        for (State const& state : states)
        {
            fell = fell || hasFallen(model, terrain, state);
            minPelvis = std::min(minPelvis, state.q[1]);
            maxPitch = std::max(maxPitch, std::abs(state.q[2]));
        }

        std::printf("\n  time  pelvisY   pitch    comX    comY  "
                    "heelL(x,y)        heelR(x,y)\n");
        for (std::size_t i = 0; i < states.size(); i += 200)
        {
            State const& state = states[i];
            Kinematics const kin = computeKinematics(model, state);
            Vec2 const com = centerOfMass(model, kin);
            Vec2 const heelL = pointPosition(kin,
                model.contacts[footContact(0, kHeelContact)]);
            Vec2 const heelR = pointPosition(kin,
                model.contacts[footContact(1, kHeelContact)]);
            std::printf(
                "%6.2f %8.4f %7.4f %7.4f %7.4f  (%7.4f,%7.4f) "
                "(%7.4f,%7.4f)\n",
                state.time,
                state.q[1],
                state.q[2],
                com.x,
                com.y,
                heelL.x,
                heelL.y,
                heelR.x,
                heelR.y);
        }

        Kinematics const kin = computeKinematics(model, states.back());
        std::printf("\nfell: %s; pelvis min height %.4f m; max |pitch| %.4f "
                    "rad\n",
            fell ? "yes" : "no",
            minPelvis,
            maxPitch);
        char const* names[] = {
            "heelL", "ballL", "toeL", "heelR", "ballR", "toeR"
        };
        for (int c = 0; c < model.contactCount; ++c)
        {
            Vec2 const p = pointPosition(kin, model.contacts[c]);
            std::printf("final %s (%.4f, %.4f)\n", names[c], p.x, p.y);
        }
        if (goal.stepFoot >= 0)
        {
            Vec2 const heel =
                pointPosition(kin,
                    model.contacts[footContact(goal.stepFoot, kHeelContact)]);
            std::printf("step goal: heel x %.4f target %.4f (error %.4f m)\n",
                heel.x,
                goal.footGoalX,
                heel.x - goal.footGoalX);
        }
        if (goal.closeFoot >= 0)
        {
            Vec2 const heel =
                pointPosition(kin,
                    model.contacts[footContact(goal.closeFoot,
                        kHeelContact)]);
            std::printf("close goal: heel x %.4f target %.4f (error %.4f m)\n",
                heel.x,
                goal.closeGoalX,
                heel.x - goal.closeGoalX);
        }
        double supportX = 0.0;
        for (int c = 0; c < model.contactCount; ++c)
        {
            supportX += pointPosition(kin, model.contacts[c]).x;
        }
        supportX /= model.contactCount;
        Vec2 const com = centerOfMass(model, kin);
        std::printf("settle: com x %.4f support centre %.4f (offset %.4f m); "
                    "com vx %.4f m/s; pitch %.4f rad\n",
            com.x,
            supportX,
            com.x - supportX,
            comVelocity(model, kin).x,
            kin.angle[0]);
    }
    constexpr int kRecordStride = 10;

    bool writeRecord(std::string const& path,
        Model const& model,
        Terrain const& terrain,
        Goal const& goal,
        Options const& options,
        SamplerConfig const& config,
        double duration,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        std::vector<uint32_t> const& windowSteps,
        std::vector<EpisodeRollout> rollouts)
    {
        Episode episode;
        episode.dofs = uint32_t(dofCount(model));
        episode.contacts = uint32_t(model.contactCount);
        episode.feet = uint32_t(footCount(model));
        episode.actuated = actuatedCount(model);
        episode.parameterVersion = kEpisodeParameterVersion;
        episode.parameters = episodeParameters(model,
            kHeight,
            options.effort,
            options.conditions.noiseSeed);
        EpisodeConfig& out = episode.config;
        out.seed = config.seed;
        out.effort = float(options.effort);
        out.hasPush = options.push ? 1 : 0;
        out.pushTime = float(options.pushSpec.startTime);
        out.pushDuration = float(options.pushSpec.duration);
        out.pushForce = float(options.pushSpec.force.x);
        out.pushBody = options.pushSpec.body;
        out.reactionDelay = float(options.conditions.reactionDelay);
        out.motorNoise = float(options.conditions.motorNoise.scale);
        out.samples = uint32_t(config.samples);
        out.iterations = uint32_t(config.iterations);
        out.robust = uint32_t(options.conditions.robustSamples);
        out.duration = float(duration);
        out.stateInterval = float(config.dt * kRecordStride);
        out.logVersion = currentRolloutLogHeader().version;
        episode.labels = episodeLabels(model, terrain, states);

        Push const* push = options.push ? &options.pushSpec : nullptr;
        float const stiffness = float(effortTone(options.effort).kpScale);
        auto drive = [&](std::size_t i)
        {
            Controls const committed = controls.empty()
                ? restControls(model)
                : controls[std::min(i, controls.size() - 1)];
            return episodeDriveRow(model, committed, stiffness);
        };
        for (std::size_t i = 0; i < states.size(); i += kRecordStride)
        {
            std::vector<float> const row =
                episodeRow(model, terrain, states, controls, push, i);
            std::vector<float> const goalRow =
                episodeGoalRow(model, goal, states[i]);
            std::vector<float> const driveRow = drive(i);
            episode.states.insert(episode.states.end(), row.begin(), row.end());
            episode.goals.insert(episode.goals.end(),
                goalRow.begin(),
                goalRow.end());
            episode.drives.insert(episode.drives.end(),
                driveRow.begin(),
                driveRow.end());
        }
        for (uint32_t step : windowSteps)
        {
            std::size_t const i =
                std::min(std::size_t(step), states.size() - 1);
            episode.windows.push_back({ step,
                episodeRow(model, terrain, states, controls, push, i),
                episodeGoalRow(model, goal, states[i]),
                drive(i) });
        }
        episode.rollouts = std::move(rollouts);
        return writeEpisode(path, episode);
    }
} // namespace

namespace
{
    int printValues(Options const& options)
    {
        ValueNet net;
        if (!net.load(options.valuePath))
        {
            std::fprintf(stderr,
                "cannot load %s\n",
                options.valuePath.c_str());
            return 1;
        }
        Episode episode;
        if (!readEpisode(options.episodePath, episode))
        {
            std::fprintf(stderr,
                "cannot read %s\n",
                options.episodePath.c_str());
            return 1;
        }
        if (episode.dofs != net.dofs()
            || episode.contacts != net.contacts())
        {
            std::fprintf(stderr, "the net and episode layouts differ\n");
            return 1;
        }
        uint32_t const size = rowSize(episode.dofs, episode.contacts);
        std::size_t const count = episode.states.size() / size;
        std::printf("# recovered %u fell %u effort %.3f push %.3f %.1f\n",
            episode.labels.recovered,
            episode.labels.fell,
            episode.config.effort,
            episode.config.pushTime,
            episode.config.pushForce);
        std::printf("# time notRecovered margin\n");
        std::size_t const stride = std::size_t(options.outStride);
        for (std::size_t i = 0; i < count; i += stride)
        {
            float const* row = episode.states.data() + i * size;
            std::printf("%.3f %.4f %.4f\n",
                row[0],
                net.evaluateRow(row, episode.config.effort),
                row[size - 1]);
        }
        return 0;
    }

    int relabel(Options const& options)
    {
        Episode episode;
        if (!readEpisode(options.episodePath, episode))
        {
            std::fprintf(stderr,
                "cannot read %s\n",
                options.episodePath.c_str());
            return 1;
        }
        Model model = makeHumanBiped(kHeight, kMass);
        applyEffort(model, effortTone(episode.config.effort));
        if (episode.dofs != uint32_t(dofCount(model))
            || episode.contacts != uint32_t(model.contactCount))
        {
            std::fprintf(stderr, "the episode is not of the biped\n");
            return 1;
        }
        bool const recovered = episode.labels.fell == 0
            && hasRecovered(model, flatTerrain(), episodeStates(episode));
        std::printf("recovered %u -> %u\n",
            episode.labels.recovered,
            recovered ? 1u : 0u);
        episode.labels.recovered = recovered ? 1 : 0;
        if (episode.version >= 2)
        {
            episode.version = kEpisodeVersion;
        }
        if (options.dropRollouts)
        {
            episode.windows.clear();
            episode.rollouts.clear();
        }
        if (!writeEpisode(options.relabelPath, episode))
        {
            std::fprintf(stderr,
                "cannot write %s\n",
                options.relabelPath.c_str());
            return 1;
        }
        return 0;
    }
} // namespace

int main(int argc, char** argv)
{
    Options options;
    if (!parseOptions(argc, argv, options))
    {
        printUsage();
        return 2;
    }
    if (!options.valuePath.empty())
    {
        return printValues(options);
    }
    if (!options.relabelPath.empty())
    {
        return relabel(options);
    }

    EffortTone const tone = effortTone(options.effort);
    Model model = makeHumanBiped(kHeight, kMass);
    applyEffort(model, tone);
    if (options.push
        && (options.pushSpec.body < 0
            || options.pushSpec.body >= model.bodyCount))
    {
        std::fprintf(stderr, "invalid push body\n");
        return 2;
    }
    Terrain const flat = flatTerrain();
    Terrain const terrain =
        options.curb != 0.0 ? curbTerrain(model, options.curb) : flat;
    if (options.bench)
        return runBench(model, terrain);

    State const start = settledStart(model, terrain);
    Goal goal = { centerOfMass(model, restState(model, flat)).y,
        -1,
        0.0,
        0.0 };
    CostWeights weights;
    weights.effort *= tone.effortWeightScale;
    double duration = 2.0;
    int samples = 128;
    if (options.task == "step")
    {
        duration = 2.4;
        goal.stepFoot = 1;
        goal.footGoalX =
            pointPosition(model,
                start,
                model.contacts[footContact(1, kHeelContact)])
                .x
            + 0.35;
        goal.footGoalTime = 1.4;
        weights.footGoal = 200.0;
        weights.comVelocity = 1.0;
        if (options.close)
        {
            duration = 3.2;
            samples = 256;
            weights.footGoal = 1200.0;
            weights.slip = 30.0;
            weights.goalLinear = 0.02;
            goal.closeFoot = 0;
            goal.closeGoalX = goal.footGoalX;
            goal.closeStartTime = 1.7;
            goal.closeGoalTime = 2.3;
            weights.closeGoal = 800.0;
            weights.settle = 300.0;
            goal.settleTime = goal.closeGoalTime;
        }
    }
    else
    {
        weights.settle = 300.0;
        if (options.push)
        {
            goal.settleTime =
                options.pushSpec.startTime + options.pushSpec.duration;
        }
    }
    if (options.duration > 0.0)
    {
        duration = options.duration;
    }
    std::string const goalError = validate(model, goal);
    if (!goalError.empty())
    {
        std::fprintf(stderr, "invalid goal: %s\n", goalError.c_str());
        return 2;
    }
    for (auto const& [name, value] : options.weights)
    {
        double* weight = findWeight(weights, name);
        if (!weight)
        {
            std::fprintf(stderr, "unknown cost term %s\n", name.c_str());
            return 2;
        }
        *weight = value;
    }

    SamplerConfig config;
    config.samples = options.samples > 0 ? options.samples : samples;
    config.iterations = options.iterations;
    config.sigma = SamplerConfig::uniformSigma(options.sigma);
    for (int j = 0; j < model.jointCount; ++j)
    {
        if (!isActuated(model.joints[j]))
        {
            config.sigma[std::size_t(j)] = 0.0;
        }
    }
    if (!options.sigmaScales.empty())
    {
        config.sigmaScaleCount = int(options.sigmaScales.size());
        std::copy(options.sigmaScales.begin(),
            options.sigmaScales.end(),
            config.sigmaScales.begin());
    }
    if (options.horizonKnots > 0)
    {
        config.horizonKnots = options.horizonKnots;
    }

    RolloutPool pool(options.threads);
    std::vector<State> bestStates;
    std::vector<Controls> bestControls;
    CostTerms bestCost{};
    uint64_t bestSeed = options.seed;
    std::string bestLogPath;
    std::vector<std::string> logPaths;
    long long steps = 0;
    auto removeLogs = [&]()
    {
        for (std::string const& path : logPaths)
        {
            std::remove(path.c_str());
        }
    };
    Conditions conditions = options.conditions;
    conditions.hasPush = options.push;
    conditions.push = options.pushSpec;
    auto const startTime = Clock::now();
    for (int k = 0; k < options.seeds; ++k)
    {
        config.seed = options.seed + uint64_t(k);
        std::string logPath = options.logPath;
        if (!logPath.empty() && options.seeds > 1)
        {
            logPath += ".seed" + std::to_string(config.seed);
        }

        std::unique_ptr<RolloutLog> log;
        if (!logPath.empty())
        {
            log = std::make_unique<RolloutLog>(logPath);
            logPaths.push_back(logPath);
            if (!log->isOpen())
            {
                std::fprintf(stderr, "cannot write %s\n", logPath.c_str());
                removeLogs();
                return 1;
            }
        }

        Search search(model,
            terrain,
            goal,
            weights,
            config,
            shiftedBestProposal,
            pool,
            log.get());
        search.setConditions(conditions);
        std::vector<uint32_t> windowSteps;
        std::vector<EpisodeRollout> rollouts;
        if (!options.recordPath.empty())
        {
            search.setRolloutObserver(
                [&](RolloutSummary const& summary)
                {
                    if (int(windowSteps.size()) <= summary.window)
                    {
                        windowSteps.push_back(uint32_t(
                            std::lround(summary.start->time / config.dt)));
                    }
                    rollouts.push_back({ uint32_t(summary.window),
                        uint16_t(summary.iteration),
                        uint16_t(summary.sample),
                        summary.fell ? 1u : 0u,
                        uint32_t(summary.stepsRun),
                        float(summary.cost),
                        float(std::min(1e9, summary.minMargin)) });
                });
        }

        std::printf("task %s, %d threads, %d samples x %d iterations, "
                    "seed %llu\n",
            options.task.c_str(),
            options.threads,
            config.samples,
            config.iterations,
            static_cast<unsigned long long>(config.seed));

        search.run(start,
            duration,
            [&](IterationReport const& report)
            {
                if (!options.quiet
                    || report.iteration + 1 == config.iterations)
                {
                    printIteration(report);
                }
            });
        steps += search.stepCount();
        if (log && !log->isOpen())
        {
            std::fprintf(stderr, "cannot write %s\n", logPath.c_str());
            removeLogs();
            return 1;
        }

        CostTerms const& cost = search.committedCost();
        std::printf("seed %llu committed cost %.4f\n",
            static_cast<unsigned long long>(config.seed),
            cost.total);
        if (k == 0 || !(bestCost.total <= cost.total))
        {
            bestStates = search.committed();
            bestControls = search.committedControls();
            bestCost = cost;
            bestSeed = config.seed;
            bestLogPath = logPath;
        }
        if (!options.recordPath.empty()
            && !writeRecord(options.recordPath,
                model,
                terrain,
                goal,
                options,
                config,
                duration,
                search.committed(),
                search.committedControls(),
                windowSteps,
                std::move(rollouts)))
        {
            std::fprintf(stderr,
                "cannot write %s\n",
                options.recordPath.c_str());
            removeLogs();
            return 1;
        }
    }
    double const seconds =
        std::chrono::duration<double>(Clock::now() - startTime).count();

    printSummary(model, terrain, goal, bestStates);
    printStability(model,
        terrain,
        bestStates,
        bestControls,
        config.dt,
        conditions,
        goal.stepFoot >= 0 ? duration - 0.5 : kBumpTime);
    std::printf("best seed %llu, committed cost %.4f |",
        static_cast<unsigned long long>(bestSeed),
        bestCost.total);
    for (std::size_t t = 0; t < kTermCount; ++t)
    {
        if (bestCost.value[t] != 0.0)
            std::printf(" %s %.4g", termName(Term(t)), bestCost.value[t]);
    }
    std::printf("\nwall %.2f s, %lld steps, %.0f steps/s per core "
                "(%d threads)\n",
        seconds,
        steps,
        steps / seconds / options.threads,
        options.threads);

    int status = 0;
    if (options.seeds > 1 && !bestLogPath.empty())
    {
        std::remove(options.logPath.c_str());
        for (std::string const& path : logPaths)
        {
            if (path != bestLogPath)
            {
                std::remove(path.c_str());
            }
        }
        if (std::rename(bestLogPath.c_str(), options.logPath.c_str()) != 0)
        {
            std::fprintf(stderr,
                "cannot rename %s to %s; best log kept at %s\n",
                bestLogPath.c_str(),
                options.logPath.c_str(),
                bestLogPath.c_str());
            status = 1;
        }
    }

    if (!options.outPath.empty())
    {
        if (!writeTrajectory(options.outPath,
                model,
                terrain,
                bestStates,
                config.dt,
                options.outStride))
        {
            std::fprintf(stderr, "cannot write %s\n", options.outPath.c_str());
            return 1;
        }
        std::printf("trajectory written to %s\n", options.outPath.c_str());
    }
    return status;
}
