using System;
using System.Runtime.InteropServices;

namespace Unity.WebRTC
{
    internal class RTCStatsCollectorCallback : SafeHandle
    {
        public Action<RTCStatsReport> onStatsDelivered;

        private RTCStatsCollectorCallback()
            : base(IntPtr.Zero, true)
        {
        }

        public void Invoke(RTCStatsReport report)
        {
            onStatsDelivered?.Invoke(report);
        }

        public override bool IsInvalid { get { return handle == IntPtr.Zero; } }

        protected override bool ReleaseHandle()
        {
            // Do not release the native object here. It belongs to the native side, which has freed it by now,
            // and its address may already belong to another object.
            onStatsDelivered = null;
            return true;
        }
    }
}
