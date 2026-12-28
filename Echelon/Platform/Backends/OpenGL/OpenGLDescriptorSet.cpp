#include "OpenGLDescriptorSet.hpp"
#include "OpenGLBuffer.hpp"
#include "OpenGLTexture.hpp"
#include "OpenGLUtils.hpp"

namespace Echelon {

    // ================================================================
    // Layout
    // ================================================================

    OpenGLDescriptorSetLayout::OpenGLDescriptorSetLayout(const DescriptorSetLayoutDesc& desc)
        : m_Bindings(desc.Bindings)
    {
    }

    // ================================================================
    // Descriptor Set
    // ================================================================

    OpenGLDescriptorSet::OpenGLDescriptorSet(const Ref<OpenGLDescriptorSetLayout>& layout)
        : m_Layout(layout)
    {
    }

    void OpenGLDescriptorSet::SetBuffer(uint32_t binding, const Ref<Buffer>& buffer,
                                         uint64_t offset, uint64_t range)
    {
        m_Buffers[binding] = { buffer, offset, range };
    }

    void OpenGLDescriptorSet::SetTexture(uint32_t binding, const Ref<Texture>& texture,
                                          const Ref<Sampler>& sampler)
    {
        // The GL path has no sampler objects: the sampler is retained and applied
        // as per-texture glTexParameter* state at Bind() time (OpenGLSampler::Apply).
        m_Textures[binding] = { texture, sampler };
    }

    void OpenGLDescriptorSet::SetStorageTexture(uint32_t binding, const Ref<Texture>& texture,
                                                uint32_t mipLevel)
    {
        m_StorageImages[binding] = { texture, mipLevel };
    }

    void OpenGLDescriptorSet::Update()
    {
        // OpenGL applies bindings at Bind() time — nothing to batch here
    }

    void OpenGLDescriptorSet::Bind(uint32_t /*setIndex*/) const
    {
        // Bind uniform / storage buffers
        for (const auto& [binding, bb] : m_Buffers) {
            auto glBuf = std::static_pointer_cast<OpenGLBuffer>(bb.buffer);
            if (!glBuf) continue;

            GLenum target = glBuf->GetTarget();
            uint64_t range = bb.range ? bb.range : glBuf->GetSize();

            if (target == GL_UNIFORM_BUFFER || target == GL_SHADER_STORAGE_BUFFER) {
                glBindBufferRange(target, binding,
                                  glBuf->GetHandle(),
                                  static_cast<GLintptr>(bb.offset),
                                  static_cast<GLsizeiptr>(range));
            }
        }

        // Bind textures to texture units, then apply the paired sampler's state.
        for (const auto& [binding, tb] : m_Textures) {
            auto glTex = std::static_pointer_cast<OpenGLTexture>(tb.texture);
            if (!glTex) continue;

            glActiveTexture(GL_TEXTURE0 + binding);
            glBindTexture(glTex->GetGLTarget(), glTex->GetHandle());

            if (auto glSampler = std::static_pointer_cast<OpenGLSampler>(tb.sampler))
                glSampler->Apply(glTex->GetGLTarget(), glTex->GetMipLevels() > 1);
        }

        // Bind storage images (compute image load/store) via glBindImageTexture.
        for (const auto& [binding, sb] : m_StorageImages) {
            auto glTex = std::static_pointer_cast<OpenGLTexture>(sb.texture);
            if (!glTex) continue;

            const GLenum internalFmt = OpenGLUtils::ToGLInternalFormat(glTex->GetFormat());
            glBindImageTexture(binding, glTex->GetHandle(), static_cast<GLint>(sb.mipLevel),
                               glTex->GetGLTarget() != GL_TEXTURE_2D, 0, GL_READ_WRITE, internalFmt);   // all layers
        }
    }

} // namespace Echelon
