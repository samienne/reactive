#include "dummyrenderqueue.h"

#include "basicfence.h"
#include "commandbuffer.h"
#include "drawcommand.h"
#include "rendercommand.h"

#include <cassert>
#include <exception>
#include <variant>

namespace ase
{

DummyRenderQueue::DummyRenderQueue() :
    drain_(std::make_shared<FenceDrain>())
{
}

void DummyRenderQueue::flush()
{
}

void DummyRenderQueue::finish()
{
}

void DummyRenderQueue::submit(CommandBuffer&& commandBuffer)
{
    std::vector<btl::future::Promise<>> signaled;

    for (auto& command : commandBuffer)
    {
        if (std::holds_alternative<FenceCommand>(command))
        {
            std::get<FenceCommand>(command).fence.getImpl<BasicFence>()
                .signal(signaled);
        }
        else if (auto* readback = std::get_if<ReadbackCommand>(&command))
        {
            readback->promise.setFailure(std::make_exception_ptr(
                        ReadbackFailure(ReadbackError::Unsupported)));
        }
        else if (auto* draw = std::get_if<DrawCommand>(&command))
        {
            assert(draw->getPipeline().matchesTarget(draw->getFramebuffer()));
        }
    }

    drain_->post(std::move(signaled));

    if (recording_)
        submissions_.push_back(std::move(commandBuffer));
}

void DummyRenderQueue::recordSubmissions(bool record)
{
    recording_ = record;
}

std::vector<CommandBuffer> const& DummyRenderQueue::getSubmissions() const
{
    return submissions_;
}

} // namespace
