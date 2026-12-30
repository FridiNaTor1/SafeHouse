using System;
using System.Numerics;

namespace SlySdk.Native;

// SafeHouse world (Z up, cm) <-> PAL/glTF preview (Y up, m).
// This is a proper rotation, so triangle order and tangent handedness are unchanged.
// Asset-specific attachment coordinates require their own conversion before this one.
internal static class ViewportBasis
{
    internal static Vector3 ToPreviewPosition(ReadOnlySpan<float> xyz) => ToPreviewPosition(ReadVector(xyz));
    internal static Vector3 ToEnginePosition(ReadOnlySpan<float> xyz) => ToEnginePosition(ReadVector(xyz));
    internal static Vector3 ToPreviewDirection(ReadOnlySpan<float> xyz) => ToPreviewDirection(ReadVector(xyz));
    internal static Vector3 ToEngineDirection(ReadOnlySpan<float> xyz) => ToEngineDirection(ReadVector(xyz));

    internal static Vector3 ToPreviewPosition(Vector3 cm) => ToPreviewDirection(cm) / 100f;
    internal static Vector3 ToEnginePosition(Vector3 metres) => Finite(ToEngineDirection(metres) * 100f);

    // Directions include basis-only normal conversion. Keep length and omit length units.
    internal static Vector3 ToPreviewDirection(Vector3 v) => Finite(new(v.X, v.Z, -v.Y));
    internal static Vector3 ToEngineDirection(Vector3 v) => Finite(new(v.X, -v.Z, v.Y));
    internal static Vector3 ToPreviewScale(Vector3 scale) => Finite(new(scale.X, scale.Z, scale.Y));
    internal static Vector3 ToEngineScale(Vector3 scale) => ToPreviewScale(scale);

    internal static Quaternion ToPreviewRotation(Quaternion q) =>
        new(ToPreviewDirection(RotationAxis(q)), q.W);
    internal static Quaternion ToEngineRotation(Quaternion q) =>
        new(ToEngineDirection(RotationAxis(q)), q.W);

    internal static Vector4 ToPreviewTangent(Vector4 tangent) =>
        new(ToPreviewDirection(TangentAxis(tangent)), tangent.W);
    internal static Vector4 ToEngineTangent(Vector4 tangent) =>
        new(ToEngineDirection(TangentAxis(tangent)), tangent.W);

    // game_host.cpp::appendEntity stores the GLM columns consecutively. Reading them as rows
    // gives the row-vector transform used by System.Numerics. Conjugate the linear part by
    // (x,z,-y) and convert only translation to metres. Preserve shear and signed scales.
    internal static Matrix4x4 ToPreviewMatrix(ReadOnlySpan<float> engineColumnMajor)
    {
        var e = engineColumnMajor;
        ValidateAffine(e);
        var t = ToPreviewPosition(e.Slice(12, 3));
        return new(
            e[0], e[2], -e[1], 0,
            e[8], e[10], -e[9], 0,
            -e[4], -e[6], e[5], 0,
            t.X, t.Y, t.Z, 1);
    }

    internal static float[] ToEngineMatrix(Matrix4x4 m)
    {
        var t = ToEnginePosition(m.Translation);
        float[] result = [
            m.M11, -m.M13, m.M12, m.M14,
            -m.M31, m.M33, -m.M32, -m.M34,
            m.M21, -m.M23, m.M22, m.M24,
            t.X, t.Y, t.Z, m.M44
        ];
        ValidateAffine(result);
        return result;
    }

    private static void ValidateAffine(ReadOnlySpan<float> m)
    {
        if (m.Length != 16 || m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1)
            throw new ArgumentException("Expected a 4 × 4 affine transform.");
        foreach (float component in m)
            if (!float.IsFinite(component)) throw new ArgumentException("Nonfinite matrix.");
    }

    private static Vector3 RotationAxis(Quaternion q) =>
        MathF.Abs(q.LengthSquared() - 1f) <= 1e-4f ? new(q.X, q.Y, q.Z)
            : throw new ArgumentException("Expected a unit quaternion.");

    private static Vector3 TangentAxis(Vector4 v) =>
        v.W is -1f or 1f ? new(v.X, v.Y, v.Z)
            : throw new ArgumentException("Expected a tangent handedness of +1 or -1.");

    private static Vector3 ReadVector(ReadOnlySpan<float> xyz) =>
        xyz.Length == 3 ? new(xyz[0], xyz[1], xyz[2])
            : throw new ArgumentException("Expected three coordinates.");

    private static Vector3 Finite(Vector3 v) =>
        float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z) ? v
            : throw new ArgumentException("Nonfinite coordinates.");
}
