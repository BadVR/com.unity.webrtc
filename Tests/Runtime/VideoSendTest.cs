using System.Collections;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace Unity.WebRTC.RuntimeTest
{
    class VideoSendTest
    {
        static IEnumerator GetFramesEncoded(SignalingPeers peers, uint[] result)
        {
            var op = peers.GetPeerStats(0);
            yield return op;
            using (RTCStatsReport report = op.Value)
                result[0] = report.Stats.Values.OfType<RTCOutboundRTPStreamStats>().Select(stats => stats.framesEncoded).FirstOrDefault();
        }

        // The encoder takes a frame once the GPU has finished it, which the plugin only learns in a later frame.
        // Each new frame is followed by a pause here, as is the last one before a source stops.
        [UnityTest, Timeout(60000)]
        [ConditionalIgnoreMultiple(ConditionalIgnore.UnsupportedPlatformOpenGL,
            "Not support VideoStreamTrack for OpenGL or without a graphics device")]
        public IEnumerator SendOnlyNewFramesSendsEachNewFrame()
        {
            const int count = 10;
            var texture = new RenderTexture(320, 240, 0, WebRTC.GetSupportedRenderTextureFormat(SystemInfo.graphicsDeviceType));
            texture.Create();
            var track = new VideoStreamTrack(texture);
            var test = new MonoBehaviourTest<SignalingPeers>();
            test.component.AddTrack(0, track);
            yield return test;
            // A track that receives video is updated in every frame, which would hide what happens without one.
            foreach (RTCRtpReceiver receiver in test.component.GetPeerReceivers(1))
                receiver.Track.Dispose();
            test.component.CoroutineUpdate();

            var encoded = new uint[1];
            for (int i = 0; i < 100 && encoded[0] < 10; i++)
            {
                yield return new WaitForSeconds(0.1f);
                yield return GetFramesEncoded(test.component, encoded);
            }
            Assume.That(encoded[0], Is.GreaterThanOrEqualTo(10u), "The encoder has not started.");

            track.SendOnlyNewFrames = true;
            yield return new WaitForSeconds(0.5f);
            yield return GetFramesEncoded(test.component, encoded);
            uint before = encoded[0];
            for (int i = 0; i < count; i++)
            {
                track.NewFrame();
                yield return new WaitForSeconds(0.1f);
            }
            yield return new WaitForSeconds(0.2f);
            yield return GetFramesEncoded(test.component, encoded);

            Assert.That(encoded[0] - before, Is.EqualTo(count));

            test.component.Dispose();
            track.Dispose();
            Object.DestroyImmediate(texture);
        }
    }
}
