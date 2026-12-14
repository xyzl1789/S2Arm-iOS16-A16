namespace Ryujinx.Graphics.Shader.IntermediateRepresentation
{
    enum IoVariable
    {
        Invalid,

        BackColorDiffuse,
        BackColorSpecular,
        BaseInstance,
        BaseVertex,
        ClipDistance,
        CtaId,
        DrawIndex,
        FogCoord,
        FragmentCoord,
        FragmentOutputColor,
        FragmentOutputDepth,
        FrontColorDiffuse,
        FrontColorSpecular,
        FrontFacing,
        GlobalId,
        InstanceId,
        InstanceIndex,
        InvocationId,
        Layer,
        PatchVertices,
        PointCoord,
        PointSize,
        Position,
        PrimitiveId,
        SubgroupEqMask,
        SubgroupGeMask,
        SubgroupGtMask,
        SubgroupLaneId,
        SubgroupLeMask,
        SubgroupLtMask,
        TessellationCoord,
        TessellationLevelInner,
        TessellationLevelOuter,
        TextureCoord,
        ThreadId,
        ThreadKill,
        UserDefined,
        VertexId,
        VertexIndex,
        ViewportIndex,
        ViewportMask,

        // S2A：没有几何着色器的设备上折掉「只选层」的几何阶段后，片元的「当前层」= 32 位无符号特化常量 SpecId 1026（缺省 0）。
        //   回放按目标层数逐层画，每层给一个值；片元读到的层号不等于它就丢弃（TranslatorContext.S2AGeometryLayerSelect）。不是接口变量，不进 IoDefinitions
        S2ALayerSel,
    }
}
