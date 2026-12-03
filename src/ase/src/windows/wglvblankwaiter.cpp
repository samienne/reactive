#include "wglvblankwaiter.h"

#include <dxgi.h>

#include <utility>

namespace ase
{

namespace
{
    // A compositor clock wait that sees no tick for this long has failed.
    constexpr DWORD kCompositorClockTimeoutMs = 250;

    // A wait shorter than this did not block, so it saw no vblank.
    constexpr std::chrono::milliseconds kMinVblankWait{ 1 };

    // Failed or non-blocking waits in a row before the waiter counts as lost.
    constexpr int kMaxBadWakes = 3;

    // How often a lost waiter tries its vblank source again.
    constexpr DWORD kRetryIntervalMs = 2000;

    IDXGIOutput* findPrimaryOutput(IDXGIFactory1& factory)
    {
        HMONITOR primary = MonitorFromPoint(POINT{ 0, 0 },
                MONITOR_DEFAULTTOPRIMARY);

        IDXGIOutput* found = nullptr;
        IDXGIAdapter1* adapter = nullptr;
        for (UINT i = 0; factory.EnumAdapters1(i, &adapter) == S_OK; ++i)
        {
            IDXGIOutput* output = nullptr;
            for (UINT j = 0; adapter->EnumOutputs(j, &output) == S_OK; ++j)
            {
                DXGI_OUTPUT_DESC desc = {};
                bool isPrimary = SUCCEEDED(output->GetDesc(&desc))
                    && desc.Monitor == primary;

                if (!found || isPrimary)
                {
                    if (found)
                        found->Release();

                    found = output;
                    output = nullptr;
                }
                else
                {
                    output->Release();
                }

                if (isPrimary)
                {
                    adapter->Release();
                    return found;
                }
            }

            adapter->Release();
        }

        return found;
    }
} // namespace

VblankWaiter::VblankWaiter(std::function<void(Clock::time_point)> onVblank,
        std::function<void()> onLost) :
    onVblank_(std::move(onVblank)),
    onLost_(std::move(onLost)),
    stopEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
    armEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
    retryEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr))
{
    if (stopEvent_ && armEvent_ && retryEvent_)
        thread_ = std::thread([this] { run(); });
}

VblankWaiter::~VblankWaiter()
{
    if (thread_.joinable())
    {
        SetEvent(stopEvent_);
        thread_.join();
    }

    for (HANDLE event : { stopEvent_, armEvent_, retryEvent_ })
    {
        if (event)
            CloseHandle(event);
    }
}

bool VblankWaiter::isAvailable() const
{
    return available_;
}

void VblankWaiter::setArmed(bool armed)
{
    if (armed)
        SetEvent(armEvent_);
    else
        ResetEvent(armEvent_);
}

void VblankWaiter::retry()
{
    SetEvent(retryEvent_);
}

void VblankWaiter::run()
{
    HANDLE const handles[] = { stopEvent_, retryEvent_ };

    for (;;)
    {
        bool proven = openSource() && wake();
        if (WaitForSingleObject(stopEvent_, 0) == WAIT_OBJECT_0)
        {
            closeSource();
            return;
        }

        if (proven)
        {
            available_ = true;
            bool stopped = pace();
            available_ = false;
            closeSource();

            if (stopped)
                return;

            onLost_();
        }
        else
        {
            closeSource();
        }

        DWORD woken = WaitForMultipleObjects(2,
                handles,
                FALSE,
                kRetryIntervalMs);
        if (woken != WAIT_OBJECT_0 + 1 && woken != WAIT_TIMEOUT)
            return;
    }
}

bool VblankWaiter::pace()
{
    HANDLE const handles[] = { stopEvent_, armEvent_ };

    int badWakes = 0;

    for (;;)
    {
        if (WaitForMultipleObjects(2, handles, FALSE, INFINITE)
                != WAIT_OBJECT_0 + 1)
        {
            return true;
        }

        auto woke = wake();
        if (WaitForSingleObject(stopEvent_, 0) == WAIT_OBJECT_0)
            return true;

        if (!woke)
        {
            if (++badWakes >= kMaxBadWakes)
                return false;

            continue;
        }

        badWakes = 0;
        onVblank_(*woke);
    }
}

std::optional<VblankWaiter::Clock::time_point> VblankWaiter::wake()
{
    auto start = Clock::now();
    bool ok = waitForVblank();

    auto now = Clock::now();
    if (!ok || now - start < kMinVblankWait)
        return std::nullopt;

    return now;
}

bool VblankWaiter::waitForVblank()
{
    // With no handles, a clock tick is the only WAIT_OBJECT_0 return; the
    // display being off returns at once with an NTSTATUS error instead.
    if (waitForCompositorClock_)
    {
        return waitForCompositorClock_(0, nullptr, kCompositorClockTimeoutMs)
            == WAIT_OBJECT_0;
    }

    return SUCCEEDED(output_->WaitForVBlank());
}

bool VblankWaiter::openSource()
{
    dcomp_ = LoadLibraryW(L"dcomp.dll");
    if (dcomp_)
    {
        waitForCompositorClock_ = reinterpret_cast<WaitForCompositorClock>(
                GetProcAddress(dcomp_, "DCompositionWaitForCompositorClock"));
        if (waitForCompositorClock_)
            return true;
    }

    using CreateFactory = HRESULT (WINAPI*)(REFIID, void**);

    dxgi_ = LoadLibraryW(L"dxgi.dll");
    if (!dxgi_)
        return false;

    auto createFactory = reinterpret_cast<CreateFactory>(
            GetProcAddress(dxgi_, "CreateDXGIFactory1"));
    if (!createFactory)
        return false;

    IDXGIFactory1* factory = nullptr;
    if (FAILED(createFactory(__uuidof(IDXGIFactory1),
                    reinterpret_cast<void**>(&factory))))
    {
        return false;
    }

    output_ = findPrimaryOutput(*factory);
    factory->Release();

    return output_ != nullptr;
}

void VblankWaiter::closeSource()
{
    if (output_)
    {
        output_->Release();
        output_ = nullptr;
    }

    waitForCompositorClock_ = nullptr;

    for (HMODULE* module : { &dcomp_, &dxgi_ })
    {
        if (*module)
        {
            FreeLibrary(*module);
            *module = nullptr;
        }
    }
}

} // namespace ase
