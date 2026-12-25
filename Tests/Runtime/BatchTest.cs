using System;
using System.Runtime.InteropServices;
using NUnit.Framework;
using UnityEngine.TestTools.Constraints;
using Is = UnityEngine.TestTools.Constraints.Is;

namespace Unity.WebRTC.RuntimeTest
{
    class BatchTest
    {
        // The native plugin reads an int32 count, then a pointer to an array of pointers.
        static IntPtr[] ReadAsNative(IntPtr batch)
        {
            var tracks = new IntPtr[Marshal.ReadInt32(batch)];
            IntPtr array = Marshal.ReadIntPtr(batch, IntPtr.Size);
            for (int i = 0; i < tracks.Length; i++)
                tracks[i] = Marshal.ReadIntPtr(array, i * IntPtr.Size);
            return tracks;
        }

        static IntPtr[] Fill(Batch batch, int first, int count)
        {
            var expected = new IntPtr[count];
            batch.Begin();
            for (int i = 0; i < count; i++)
            {
                expected[i] = new IntPtr(first + i);
                batch.Add(expected[i]);
            }
            return expected;
        }

        [Test]
        public void KeepsEveryTrackWhenItGrows([Values(0, 1, 32, 33, 200)] int count)
        {
            var batch = new Batch();
            var expected = Fill(batch, 1, count);

            NUnit.Framework.Assert.That(batch.Count, NUnit.Framework.Is.EqualTo(count));
            NUnit.Framework.Assert.That(ReadAsNative(batch.Ptr), NUnit.Framework.Is.EqualTo(expected));
            batch.Dispose();
        }

        [Test]
        public void PreviousFrameIsNotOverwritten()
        {
            var batch = new Batch();
            var submittedList = Fill(batch, 1000, 40);
            IntPtr submitted = batch.Ptr;

            // The rendering thread may still read the last list while the main thread prepares the next ones.
            Fill(batch, 2000, 100);
            Fill(batch, 3000, 5);

            NUnit.Framework.Assert.That(ReadAsNative(submitted), NUnit.Framework.Is.EqualTo(submittedList));
            batch.Dispose();
        }

        [Test]
        public void FillingDoesNotAllocateManagedMemory()
        {
            var batch = new Batch();
            NUnit.Framework.Assert.That(() =>
            {
                batch.Begin();
                batch.Add(new IntPtr(1));
            }, Is.Not.AllocatingGCMemory());
            batch.Dispose();
        }

        [Test]
        public void DisposeTwice()
        {
            var batch = new Batch();
            batch.Dispose();
            NUnit.Framework.Assert.That(() => batch.Dispose(), Throws.Nothing);
        }
    }
}
