using System.Text;
using CleverPq;

static void Assert(bool cond, string msg)
{
    if (!cond) throw new Exception($"Assertion failed: {msg}");
}

foreach (var v in new[] { MlKemVariant.MlKem768, MlKemVariant.MlKem1024 })
{
    var (ek, dk) = MlKem.GenerateKeyPair(v);
    var (ct, ss1) = MlKem.Encapsulate(v, ek);
    var ss2 = MlKem.Decapsulate(v, dk, ct);
    Assert(ss1.AsSpan().SequenceEqual(ss2), $"ML-KEM mismatch for {v}");
}

byte[] msg = Encoding.UTF8.GetBytes("clever-pq dotnet test");
byte[] ctx = Encoding.UTF8.GetBytes("dotnet-ctx");

foreach (var v in new[] { MlDsaVariant.MlDsa44, MlDsaVariant.MlDsa65, MlDsaVariant.MlDsa87 })
{
    var (pk, sk) = MlDsa.GenerateKeyPair(v);
    var sig = MlDsa.Sign(v, sk, msg, ctx);
    Assert(MlDsa.Verify(v, pk, msg, sig, ctx), $"ML-DSA verify failed for {v}");
    sig[0] ^= 1;
    Assert(!MlDsa.Verify(v, pk, msg, sig, ctx), $"ML-DSA tamper accepted for {v}");
}

foreach (var s in new[] { SlhDsaSet.Sha2_128f, SlhDsaSet.Shake_128f, SlhDsaSet.Sha2_128s })
{
    var (pk, sk) = SlhDsa.GenerateKeyPair(s);
    var sig = SlhDsa.Sign(s, sk, msg, ctx);
    Assert(SlhDsa.Verify(s, pk, msg, sig, ctx), $"SLH-DSA verify failed for {s}");
    sig[0] ^= 0x80;
    Assert(!SlhDsa.Verify(s, pk, msg, sig, ctx), $"SLH-DSA tamper accepted for {s}");
}

if (!OperatingSystem.IsWindows())
{
    var (pk, sk) = SlhDsa.GenerateKeyPair(SlhDsaSet.Sha2_128f);
    using var signer = new SlhDsaSigner(SlhDsaSet.Sha2_128f, sk, threads: 4, cachedLayers: 1);
    var sig = signer.Sign(msg, ctx);
    Assert(SlhDsa.Verify(SlhDsaSet.Sha2_128f, pk, msg, sig, ctx), "Signer verify failed");
}

Console.WriteLine(".NET/C# bindings: PASS (ML-KEM, ML-DSA, SLH-DSA + 4T cached Signer)");
