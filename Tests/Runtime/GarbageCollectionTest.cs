using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace Unity.WebRTC.RuntimeTest
{
    /// <summary>
    /// Finalizers run on the garbage collector's thread while the main thread keeps using the package.
    /// </summary>
    class GarbageCollectionTest
    {
        // Occupies the finalizer thread until it is disposed, so that a test controls when other finalizers run.
        sealed class FinalizerBlocker : IDisposable
        {
            class Blocker
            {
                readonly FinalizerBlocker m_Parent;

                public Blocker(FinalizerBlocker parent)
                {
                    m_Parent = parent;
                }

                ~Blocker()
                {
                    m_Parent.m_Started.Set();
                    m_Parent.m_Release.Wait(10000);
                }
            }

            readonly ManualResetEventSlim m_Started = new ManualResetEventSlim();
            readonly ManualResetEventSlim m_Release = new ManualResetEventSlim();

            public FinalizerBlocker()
            {
                CreateBlockers();
                ClearStack(64);
                GC.Collect();
                Assert.That(m_Started.Wait(5000), Is.True, "The finalizer thread did not start.");
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            void CreateBlockers()
            {
                for (int i = 0; i < 4; i++)
                    new Blocker(this);
            }

            public void Dispose()
            {
                m_Release.Set();
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        static void CreateObjects(int count)
        {
            for (int i = 0; i < count; i++)
            {
                var peer = new RTCPeerConnection();
                peer.AddTransceiver(TrackKind.Audio);
                peer.AddTransceiver(TrackKind.Video);
                foreach (RTCRtpTransceiver transceiver in peer.GetTransceivers())
                {
                    Assert.That(transceiver.Sender, Is.Not.Null);
                    Assert.That(transceiver.Receiver.Track, Is.Not.Null);
                }
                peer.CreateDataChannel("test");
                var stream = new MediaStream();
                stream.AddTrack(new AudioStreamTrack());
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        static List<WeakReference> GetTransceivers(RTCPeerConnection peer)
        {
            return peer.GetTransceivers().Select(transceiver => new WeakReference(transceiver)).ToList();
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        static void AddTransceivers(RTCPeerConnection peer, int count)
        {
            for (int i = 0; i < count; i++)
                peer.AddTransceiver(TrackKind.Audio);
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        static List<(IntPtr stream, IntPtr track)> CreateStreamsAndTracks(Texture texture, int count)
        {
            return Enumerable.Range(0, count).Select(_ => (new MediaStream().self, new VideoStreamTrack(texture).self)).ToList();
        }

        // The garbage collector scans the stack conservatively. Overwrite what earlier calls left there.
        [MethodImpl(MethodImplOptions.NoInlining)]
        static int ClearStack(int depth)
        {
            return depth == 0 ? 0 : ClearStack(depth - 1) + 1;
        }

        [UnityTest, Timeout(120000)]
        [ConditionalIgnoreMultiple(ConditionalIgnore.UnsupportedPlatformOpenGL,
            "Not support VideoStreamTrack for OpenGL or without a graphics device")]
        public IEnumerator CreateObjectsWhileOthersAreCollected()
        {
            for (int i = 0; i < 150; i++)
            {
                CreateObjects(4);
                ClearStack(64);
                GC.Collect();
                if (i % 5 == 0)
                    yield return null;
            }
            GC.Collect();
            GC.WaitForPendingFinalizers();
            yield return null;
        }

        [UnityTest, Timeout(120000)]
        public IEnumerator GetTransceiversWhileWrappersAreCollected()
        {
            using (var peer = new RTCPeerConnection())
            {
                AddTransceivers(peer, 16);
                for (int i = 0; i < 60; i++)
                {
                    ClearStack(64);
                    GC.Collect();
                    for (int j = 0; j < 20; j++)
                        Assert.That(GetTransceivers(peer), Has.Count.EqualTo(16));
                    if (i % 5 == 0)
                        yield return null;
                }
            }
        }

        [UnityTest, Timeout(60000)]
        public IEnumerator WrapperCreatedBeforeFinalizerRunsStaysValid()
        {
            const int count = 16;
            using (var peer = new RTCPeerConnection())
            using (var blocker = new FinalizerBlocker())
            {
                AddTransceivers(peer, count);

                // The wrappers are collected, but their finalizers have to wait.
                List<WeakReference> collected = GetTransceivers(peer);
                ClearStack(64);
                GC.Collect();
                Assume.That(collected.Any(reference => !reference.IsAlive), "No wrapper has been collected.");

                RTCRtpTransceiver[] current = peer.GetTransceivers().ToArray();
                blocker.Dispose();
                GC.WaitForPendingFinalizers();
                yield return null;
                yield return null;

                Assert.That(peer.GetTransceivers().ToArray(), Is.EqualTo(current), "Another wrapper has replaced one that is still in use.");
                foreach (RTCRtpTransceiver transceiver in current)
                    Assert.That(WebRTC.Table.ContainsKey(transceiver.self), Is.True);
            }
        }

        [UnityTest, Timeout(60000)]
        [ConditionalIgnoreMultiple(ConditionalIgnore.UnsupportedPlatformOpenGL,
            "Not support VideoStreamTrack for OpenGL or without a graphics device")]
        public IEnumerator StreamAndTrackCreatedBeforeFinalizerRunsStayUsable()
        {
            var texture = new RenderTexture(256, 256, 0, WebRTC.GetSupportedRenderTextureFormat(SystemInfo.graphicsDeviceType));
            texture.Create();
            using (var blocker = new FinalizerBlocker())
            {
                List<(IntPtr stream, IntPtr track)> created = CreateStreamsAndTracks(texture, 16);
                ClearStack(64);
                GC.Collect();
                (IntPtr ptrStream, IntPtr ptrTrack) = created.FirstOrDefault(pair => WebRTC.Table[pair.stream] == null && WebRTC.Table[pair.track] == null);
                Assume.That(ptrStream, Is.Not.EqualTo(IntPtr.Zero), "No stream and track have been collected.");

                MediaStream stream = WebRTC.FindOrCreate(ptrStream, ptr => new MediaStream(ptr));
                MediaStreamTrack track = WebRTC.FindOrCreate(ptrTrack, MediaStreamTrack.Create);
                blocker.Dispose();
                GC.WaitForPendingFinalizers();
                yield return null;
                yield return null;

                // Without an entry the native object is gone as well.
                Assert.That(WebRTC.Table.ContainsKey(ptrStream), Is.True);
                Assert.That(WebRTC.Table.ContainsKey(ptrTrack), Is.True);
                Assert.That(VideoStreamTrack.s_tracks.ContainsKey(ptrTrack), Is.True);

                MediaStreamTrack added = null;
                stream.OnAddTrack = e => added = e.Track;
                stream.AddTrack(track);
                yield return new WaitUntilWithTimeout(() => added != null, 5000);
                Assert.That(added, Is.EqualTo(track));

                stream.Dispose();
                track.Dispose();
            }
            Object.DestroyImmediate(texture);
        }
    }
}
