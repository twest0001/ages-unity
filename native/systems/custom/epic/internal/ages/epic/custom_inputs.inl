// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/Operations.cpp (operand traversal)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* The one description of which fields of each op are inputs, shared by the VM's
 * scheduling and its reference counting. Included by custom_vm.h. The loader
 * (custom_model.cpp) additionally checks each input's type. */
namespace ages {
namespace custom {

template <class Fn>
void for_each_input(const Model& m, Address at, uint32_t lod_first, uint32_t lod_count, Fn&& fn)
{
    auto in = [&fn](Address a) { if (a) fn(a); };
    auto word = [](const uint8_t* p, uint32_t i) { uint32_t v; memcpy(&v, p + 4u * i, 4); return v; };
    switch (OpType(m.op_header(at).type)) {
    case OpType::BoolEqualIntConst: in(m.args<EqualConstArgs>(at).value); break;
    case OpType::BoolNot:
    case OpType::ColorLinearToSrgb:
    case OpType::ImageLuminance:
    case OpType::ImageInvert:
    case OpType::LayoutPack: in(m.args<UnaryArgs>(at).a); break;
    case OpType::BoolAnd:
    case OpType::BoolOr:
    case OpType::ImageResizeLike:
    case OpType::ImageSaturate:
    case OpType::ImageBinarise:
    case OpType::LayoutMerge:
    case OpType::LayoutRemoveBlocks:
    case OpType::MeshDifference:
    case OpType::MeshMaskClipMesh:
    case OpType::MeshMaskDiff: { const auto a = m.args<BinaryArgs>(at); in(a.a); in(a.b); break; }
    case OpType::ScalarArithmetic:
    case OpType::ColorArithmetic: { const auto a = m.args<ArithmeticArgs>(at); in(a.a); in(a.b); break; }
    case OpType::ColorSampleImage: { const auto a = m.args<ColorSampleImageArgs>(at); in(a.image); in(a.x); in(a.y); break; }
    case OpType::ColorSwizzle: { const auto a = m.args<ColorSwizzleArgs>(at); for (Address s : a.source) in(s); break; }
    case OpType::ColorFromScalars: { const auto a = m.args<ColorFromScalarsArgs>(at); for (Address s : a.v) in(s); break; }
    case OpType::Conditional: in(m.args<ConditionalArgs>(at).condition); break;
    case OpType::Switch: in(m.args<SwitchArgs>(at).variable); break;
    case OpType::ImageLayer:
    case OpType::ImageLayerColor: { const auto a = m.args<ImageLayerArgs>(at); in(a.base); in(a.mask); in(a.blended); break; }
    case OpType::ImagePixelFormat: in(m.args<ImagePixelFormatArgs>(at).source); break;
    case OpType::ImageMipmap: in(m.args<ImageMipmapArgs>(at).source); break;
    case OpType::ImageResize: in(m.args<ImageResizeArgs>(at).source); break;
    case OpType::ImageResizeRel: in(m.args<ImageResizeRelArgs>(at).source); break;
    case OpType::ImageBlankLayout: in(m.args<ImageBlankLayoutArgs>(at).layout); break;
    case OpType::ImageCompose: {
        const auto a = m.args<ImageComposeArgs>(at); in(a.layout); in(a.base); in(a.block_image); in(a.mask); break;
    }
    case OpType::ImageMultiCompose: {
        const auto a = m.args<ImageMultiComposeArgs>(at); in(a.layout); in(a.source_layout); in(a.base); in(a.source); break;
    }
    case OpType::ImageInterpolate: {
        const auto a = m.args<ImageInterpolateArgs>(at); in(a.factor); for (Address t : a.targets) in(t); break;
    }
    case OpType::ImageSwizzle: { const auto a = m.args<ImageSwizzleArgs>(at); for (Address s : a.source) in(s); break; }
    case OpType::ImageColorMap: { const auto a = m.args<ImageColorMapArgs>(at); in(a.base); in(a.mask); in(a.map); break; }
    case OpType::ImagePlainColor: in(m.args<ImagePlainColorArgs>(at).color); break;
    case OpType::ImageCrop: in(m.args<ImageCropArgs>(at).source); break;
    case OpType::ImagePatch: { const auto a = m.args<ImagePatchArgs>(at); in(a.base); in(a.patch); break; }
    case OpType::LayoutFromMesh: in(m.args<LayoutFromMeshArgs>(at).mesh); break;
    case OpType::MeshApplyLayout: { const auto a = m.args<MeshApplyLayoutArgs>(at); in(a.mesh); in(a.layout); break; }
    case OpType::MeshPrepareLayout: { const auto a = m.args<MeshPrepareLayoutArgs>(at); in(a.mesh); in(a.layout); break; }
    case OpType::MeshMorph: { const auto a = m.args<MeshMorphArgs>(at); in(a.base); in(a.factor); break; }
    case OpType::MeshMerge: { const auto a = m.args<MeshMergeArgs>(at); in(a.base); in(a.added); break; }
    case OpType::MeshRemoveMask: { const auto a = m.args<MeshRemoveMaskArgs>(at); in(a.source); in(a.mask); break; }
    case OpType::MeshFormat: { const auto a = m.args<MeshFormatArgs>(at); in(a.source); in(a.format); break; }
    case OpType::MeshExtractLayoutBlock: in(m.args<MeshExtractBlockArgs>(at).mesh); break;
    case OpType::MeshTransform: in(m.args<MeshTransformArgs>(at).source); break;
    case OpType::MeshClipWithMesh: { const auto a = m.args<MeshClipArgs>(at); in(a.source); in(a.clip); break; }
    case OpType::SurfaceNew: {
        const auto a = m.args<SurfaceNewArgs>(at);
        in(a.mesh);
        const uint8_t* p = m.tail<SurfaceNewArgs>(at);
        for (uint32_t i = 0; i < a.value_count; ++i) in(word(p, i * 3u + 2u)); /* SurfaceValueRef::at */
        break;
    }
    case OpType::LodNew:
    case OpType::ObjectNew: {
        const auto a = m.args<ListArgs>(at);
        const uint8_t* p = m.tail<ListArgs>(at);
        for (uint32_t i = 0; i < a.count; ++i) in(word(p, i));
        break;
    }
    case OpType::ComponentNew: {
        const auto a = m.args<ListArgs>(at);
        const uint8_t* p = m.tail<ListArgs>(at);
        const uint32_t end = lod_count && lod_first + lod_count < a.count ? lod_first + lod_count : a.count;
        for (uint32_t i = lod_first; i < end; ++i) in(word(p, i));
        break;
    }
    default: break; /* constants, parameters, ops not yet ported */
    }
}

} // namespace custom
} // namespace ages
