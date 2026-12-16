#include "Buffer.h"
#include "CommandBuffer.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Pipeline.h"

#include <chrono>
void CommandBuffer::CreateCommandBuffer(VkCommandBuffer& outCmdBuffer, const VkCommandPool& poolToAllocateFrom)
{
    // Allocate the memory for the command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool        = poolToAllocateFrom;
    allocInfo.commandBufferCount = 1;

    ENSURE(
        vkAllocateCommandBuffers(EngineInternal::GetContext().GetDevice()->GetVKDevice(), &allocInfo, &outCmdBuffer) == VK_SUCCESS,
        "Failed to allocate command buffer memory");
}
void CommandBuffer::CreateCommandBufferPool(uint32_t queueFamilyIndex, VkCommandPool& outCmdPool)
{
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamilyIndex; // The command buffer created from this command pool
                                                  // must be submitted to a queue allocated from this
                                                  // queueFamilyIndex.

    ENSURE(vkCreateCommandPool(EngineInternal::GetContext().GetDevice()->GetVKDevice(), &poolInfo, nullptr, &outCmdPool) == VK_SUCCESS, "Failed to create command pool!");
}
void CommandBuffer::BeginRecording(const VkCommandBuffer& cmdBuffer)
{
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags            = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    beginInfo.pInheritanceInfo = nullptr; // Optional

    ENSURE(vkBeginCommandBuffer(cmdBuffer, &beginInfo) == VK_SUCCESS, "Failed to begin recording command buffer");
}
void CommandBuffer::EndRecording(const VkCommandBuffer& cmdBuffer)
{
    ENSURE(vkEndCommandBuffer(cmdBuffer) == VK_SUCCESS, "Failed to record command buffer");
}
void CommandBuffer::BeginRenderPass(VkCommandBuffer cmdBuffer, const VkRenderPassBeginInfo& renderPassBeginInfo, VkSubpassContents contents)
{
    vkCmdBeginRenderPass(cmdBuffer, &renderPassBeginInfo, contents);
}
void CommandBuffer::EndRenderPass(const VkCommandBuffer& cmdBuffer)
{
    vkCmdEndRenderPass(cmdBuffer);
}
void CommandBuffer::BindPipeline(const VkCommandBuffer& cmdBuffer, VkPipelineBindPoint bindPoint, const Ref<Pipeline>& pipeline)
{
    vkCmdBindPipeline(cmdBuffer, bindPoint, pipeline->GetHandle());
}
void CommandBuffer::BindVertexBuffer(const VkCommandBuffer& cmdBuffer, uint32_t firstBinding, uint32_t bindingCount, const VkBuffer& VBO, const VkDeviceSize& offset)
{
    vkCmdBindVertexBuffers(cmdBuffer, firstBinding, bindingCount, &VBO, &offset);
}
void CommandBuffer::BindIndexBuffer(const VkCommandBuffer& cmdBuffer, uint32_t offset, const VkBuffer& IBO, VkIndexType indexType)
{
    vkCmdBindIndexBuffer(cmdBuffer, IBO, offset, indexType);
}
void CommandBuffer::DrawIndexed(
    const VkCommandBuffer& cmdBuffer,
    uint32_t               indicesCount,
    uint32_t               instanceCount,
    uint32_t               firstIndex,
    uint32_t               vertexOffset,
    uint32_t               firstInstance)
{
    vkCmdDrawIndexed(cmdBuffer, indicesCount, instanceCount, firstIndex, vertexOffset, firstInstance);
}
void CommandBuffer::Draw(const VkCommandBuffer& cmdBuffer, uint32_t vertexCount)
{
    vkCmdDraw(cmdBuffer, vertexCount, 1, 0, 0);
}
void CommandBuffer::FreeCommandBuffer(const VkCommandBuffer& cmdBuffer, const VkCommandPool& cmdPool, const VkQueue& queueToWaitFor)
{
    vkQueueWaitIdle(queueToWaitFor);
    vkFreeCommandBuffers(EngineInternal::GetContext().GetDevice()->GetVKDevice(), cmdPool, 1, &cmdBuffer);
}
void CommandBuffer::Submit(const VkCommandBuffer& cmdBuffer, const VkQueue& queue)
{
    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &cmdBuffer;

    vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE);
}
void CommandBuffer::Reset(const VkCommandBuffer& cmdBuffer)
{
    // vkQueueWaitIdle(EngineInternal::GetContext().GetDevice()->GetGraphicsQueue());
    vkResetCommandBuffer(cmdBuffer, 0);
}
void CommandBuffer::DestroyCommandPool(const VkCommandPool& pool)
{
    vkDestroyCommandPool(EngineInternal::GetContext().GetDevice()->GetVKDevice(), pool, nullptr);
}
void CommandBuffer::PushConstants(
    const VkCommandBuffer&  cmdBuffer,
    const VkPipelineLayout& pipelineLayout,
    VkShaderStageFlags      shaderStage,
    uint32_t                offset,
    uint32_t                size,
    const void*             pValues)
{
    vkCmdPushConstants(cmdBuffer, pipelineLayout, shaderStage, offset, size, pValues);
}
void CommandBuffer::SetViewportAndScissor(VkCommandBuffer InCmd, VkExtent2D InExtent)
{
    const VkViewport viewport{ 0.0f, 0.0f, static_cast<float>(InExtent.width), static_cast<float>(InExtent.height), 0.0f, 1.0f };
    const VkRect2D   scissor{ { 0, 0 }, InExtent };
    vkCmdSetViewport(InCmd, 0, 1, &viewport);
    vkCmdSetScissor(InCmd, 0, 1, &scissor);
}
