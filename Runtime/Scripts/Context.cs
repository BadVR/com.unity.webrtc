using System;
using System.Runtime.InteropServices;
using System.Threading;
using UnityEngine;

#if UNITY_EDITOR
using UnityEditor;
#endif

namespace Unity.WebRTC
{
    // Ensure class initializer is called whenever scripts recompile
#if UNITY_EDITOR
    [InitializeOnLoad]
#endif
    class ContextManager
    {
#if UNITY_EDITOR
        static ContextManager()
        {
            Init();
        }

        static void OnBeforeAssemblyReload()
        {
            WebRTC.DisposeInternal();
        }

        static void OnAfterAssemblyReload()
        {
            WebRTC.InitializeInternal();
        }

        internal static void Init()
        {
            AssemblyReloadEvents.beforeAssemblyReload += OnBeforeAssemblyReload;
            AssemblyReloadEvents.afterAssemblyReload += OnAfterAssemblyReload;
            EditorApplication.quitting += Quit;
        }
#else
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        internal static void Init()
        {
            Application.quitting += Quit;
            WebRTC.InitializeInternal();
        }
#endif
        internal static void Quit()
        {
#if UNITY_EDITOR
            AssemblyReloadEvents.beforeAssemblyReload -= OnBeforeAssemblyReload;
            AssemblyReloadEvents.afterAssemblyReload -= OnAfterAssemblyReload;
#endif
            WebRTC.DisposeInternal();
        }
    }

    /// <summary>
    /// The list of video tracks handed to the native plugin on the rendering thread once per frame.
    /// </summary>
    /// <remarks>
    /// The rendering thread reads a submitted list later than the main thread writes it, so each frame uses the
    /// next of a few buffers. A buffer is only rewritten or resized once it is <see cref="k_BufferCount"/> frames
    /// old. The lists are written straight to unmanaged memory: marshalling a struct that holds a managed array
    /// makes IL2CPP allocate a native copy of the array on every call, and nothing frees it.
    /// </remarks>
    internal unsafe class Batch
    {
        // Keep in sync with BatchData in UnityRenderEvent.cpp.
        [StructLayout(LayoutKind.Sequential)]
        struct BatchData
        {
            public int tracksCount;
            public IntPtr* tracks;
        }

        const int k_BufferCount = 4;
        const int k_CapacityStep = 32;

        // Each buffer is one block: a BatchData followed by the array its tracks field points to.
        readonly IntPtr[] m_Buffers = new IntPtr[k_BufferCount];
        readonly int[] m_Capacities = new int[k_BufferCount];
        int m_Index;

        /// <summary>
        /// The buffer being filled, to be passed to the render event.
        /// </summary>
        public IntPtr Ptr => m_Buffers[m_Index];

        public int Count => ((BatchData*)Ptr)->tracksCount;

        public Batch()
        {
            for (int i = 0; i < k_BufferCount; i++)
                Allocate(i, k_CapacityStep);
        }

        ~Batch()
        {
            this.Dispose();
        }

        public void Dispose()
        {
            for (int i = 0; i < k_BufferCount; i++)
            {
                Marshal.FreeHGlobal(m_Buffers[i]);
                m_Buffers[i] = IntPtr.Zero;
                m_Capacities[i] = 0;
            }
            GC.SuppressFinalize(this);
        }

        /// <summary>
        /// Starts an empty list in the next buffer.
        /// </summary>
        public void Begin()
        {
            m_Index = (m_Index + 1) % k_BufferCount;
            ((BatchData*)Ptr)->tracksCount = 0;
        }

        public void Add(IntPtr trackData)
        {
            int count = Count;
            if (count == m_Capacities[m_Index])
                Allocate(m_Index, count + k_CapacityStep);

            var data = (BatchData*)Ptr;
            data->tracks[count] = trackData;
            data->tracksCount = count + 1;
        }

        // Replaces a buffer with a larger one, keeping its content.
        void Allocate(int index, int capacity)
        {
            IntPtr previous = m_Buffers[index];
            IntPtr buffer = Marshal.AllocHGlobal(sizeof(BatchData) + sizeof(IntPtr) * capacity);

            var data = (BatchData*)buffer;
            data->tracks = (IntPtr*)(data + 1);
            data->tracksCount = 0;
            if (previous != IntPtr.Zero)
            {
                var previousData = (BatchData*)previous;
                data->tracksCount = previousData->tracksCount;
                for (int i = 0; i < previousData->tracksCount; i++)
                    data->tracks[i] = previousData->tracks[i];
                Marshal.FreeHGlobal(previous);
            }

            m_Buffers[index] = buffer;
            m_Capacities[index] = capacity;
        }

        public void Submit(bool flush = false)
        {
            WebRTC.Context.BatchUpdate(flush ? IntPtr.Zero : Ptr);
            VideoUpdateMethods.Flush();
        }
    }

    internal class Context : IDisposable
    {
        internal IntPtr self;
        internal WeakReferenceTable table;
        internal bool limitTextureSize;

        private int id;
        private bool disposed;

        private IntPtr batchUpdateFunction;
        private int batchUpdateEventID = -1;
        private IntPtr textureUpdateFunction;

        internal Batch batch;

        public static Context Create(int id = 0)
        {
            var ptr = NativeMethods.ContextCreate(id);
            return new Context(ptr, id);
        }

        public bool IsNull
        {
            get { return self == IntPtr.Zero; }
        }

        private Context(IntPtr ptr, int id)
        {
            self = ptr;
            this.id = id;
            this.table = new WeakReferenceTable();
            this.batch = new Batch();
        }

        ~Context()
        {
            this.Dispose();
        }

        public void Dispose()
        {
            if (this.disposed)
            {
                return;
            }
            if (self != IntPtr.Zero)
            {
                foreach (var value in table.CopiedValues)
                {
                    if (value == null)
                        continue;
                    var disposable = value as IDisposable;
                    disposable?.Dispose();
                }
                table.Clear();

                // Release buffers on the rendering thread
                batch.Submit(true);

                NativeMethods.ContextDestroy(id);
                self = IntPtr.Zero;
            }
            this.disposed = true;
            GC.SuppressFinalize(this);
        }

        public void AddRefPtr(IntPtr ptr)
        {
            NativeMethods.ContextAddRefPtr(self, ptr);
        }

        public void DeleteRefPtr(IntPtr ptr)
        {
            NativeMethods.ContextDeleteRefPtr(self, ptr);
        }

        public IntPtr CreateFrameTransformer()
        {
            return NativeMethods.ContextCreateFrameTransformer(self);
        }

        public IntPtr CreatePeerConnection()
        {
            return NativeMethods.ContextCreatePeerConnection(self);
        }

        public IntPtr CreatePeerConnection(string conf)
        {
            return NativeMethods.ContextCreatePeerConnectionWithConfig(self, conf);
        }

        public void DeletePeerConnection(IntPtr ptr)
        {
            NativeMethods.ContextDeletePeerConnection(self, ptr);
        }

        public IntPtr PeerConnectionGetReceivers(IntPtr ptr, out ulong length)
        {
            return NativeMethods.PeerConnectionGetReceivers(self, ptr, out length);
        }

        public IntPtr PeerConnectionGetSenders(IntPtr ptr, out ulong length)
        {
            return NativeMethods.PeerConnectionGetSenders(self, ptr, out length);
        }

        public IntPtr PeerConnectionGetTransceivers(IntPtr ptr, out ulong length)
        {
            return NativeMethods.PeerConnectionGetTransceivers(self, ptr, out length);
        }

        public CreateSessionDescriptionObserver PeerConnectionCreateOffer(IntPtr ptr, ref RTCOfferAnswerOptions options)
        {
            return NativeMethods.PeerConnectionCreateOffer(self, ptr, ref options);
        }

        public CreateSessionDescriptionObserver PeerConnectionCreateAnswer(IntPtr ptr, ref RTCOfferAnswerOptions options)
        {
            return NativeMethods.PeerConnectionCreateAnswer(self, ptr, ref options);
        }

        public IntPtr CreateDataChannel(IntPtr ptr, string label, ref RTCDataChannelInitInternal options)
        {
            return NativeMethods.ContextCreateDataChannel(self, ptr, label, ref options);
        }

        public void DeleteDataChannel(IntPtr ptr)
        {
            NativeMethods.ContextDeleteDataChannel(self, ptr);
        }

        public void DataChannelRegisterOnMessage(IntPtr channel, DelegateNativeOnMessage callback)
        {
            NativeMethods.DataChannelRegisterOnMessage(self, channel, callback);
        }
        public void DataChannelRegisterOnOpen(IntPtr channel, DelegateNativeOnOpen callback)
        {
            NativeMethods.DataChannelRegisterOnOpen(self, channel, callback);
        }
        public void DataChannelRegisterOnClose(IntPtr channel, DelegateNativeOnClose callback)
        {
            NativeMethods.DataChannelRegisterOnClose(self, channel, callback);
        }
        public void DataChannelRegisterOnError(IntPtr channel, DelegateNativeOnError callback)
        {
            NativeMethods.DataChannelRegisterOnError(self, channel, callback);
        }
        public IntPtr CreateMediaStream(string label)
        {
            return NativeMethods.ContextCreateMediaStream(self, label);
        }

        public void RegisterMediaStreamObserver(MediaStream stream)
        {
            NativeMethods.ContextRegisterMediaStreamObserver(self, stream.GetSelfOrThrow());
        }

        public void UnRegisterMediaStreamObserver(MediaStream stream)
        {
            NativeMethods.ContextUnRegisterMediaStreamObserver(self, stream.GetSelfOrThrow());
        }

        public void MediaStreamRegisterOnAddTrack(MediaStream stream, DelegateNativeMediaStreamOnAddTrack callback)
        {
            NativeMethods.MediaStreamRegisterOnAddTrack(self, stream.GetSelfOrThrow(), callback);
        }

        public void MediaStreamRegisterOnRemoveTrack(MediaStream stream, DelegateNativeMediaStreamOnRemoveTrack callback)
        {
            NativeMethods.MediaStreamRegisterOnRemoveTrack(self, stream.GetSelfOrThrow(), callback);
        }

        public IntPtr CreateAudioTrackSink()
        {
            return NativeMethods.ContextCreateAudioTrackSink(self);
        }

        public void DeleteAudioTrackSink(IntPtr sink)
        {
            NativeMethods.ContextDeleteAudioTrackSink(self, sink);
        }

        public IntPtr GetBatchUpdateEventFunc()
        {
            return NativeMethods.GetBatchUpdateEventFunc(self);
        }

        public int GetBatchUpdateEventID()
        {
            return NativeMethods.GetBatchUpdateEventID();
        }

        public IntPtr GetUpdateTextureFunc()
        {
            return NativeMethods.GetUpdateTextureFunc(self);
        }

        public IntPtr CreateVideoTrackSource()
        {
            return NativeMethods.ContextCreateVideoTrackSource(self);
        }

        public IntPtr CreateAudioTrackSource()
        {
            return NativeMethods.ContextCreateAudioTrackSource(self);
        }

        public IntPtr CreateAudioTrack(string label, IntPtr trackSource)
        {
            return NativeMethods.ContextCreateAudioTrack(self, label, trackSource);
        }

        public IntPtr CreateVideoTrack(string label, IntPtr source)
        {
            return NativeMethods.ContextCreateVideoTrack(self, label, source);
        }

        public void StopMediaStreamTrack(IntPtr track)
        {
            NativeMethods.ContextStopMediaStreamTrack(self, track);
        }

        public IntPtr CreateVideoRenderer(
            DelegateVideoFrameResize callback, bool needFlip)
        {
            return NativeMethods.CreateVideoRenderer(self, callback, needFlip);
        }

        public void DeleteVideoRenderer(IntPtr sink)
        {
            NativeMethods.DeleteVideoRenderer(self, sink);
        }

        public IntPtr GetStatsList(IntPtr report, out ulong length, ref IntPtr types)
        {
            return NativeMethods.ContextGetStatsList(self, report, out length, ref types);
        }

        public void DeleteStatsReport(IntPtr report)
        {
            NativeMethods.ContextDeleteStatsReport(self, report);
        }

        public void GetSenderCapabilities(TrackKind kind, out IntPtr capabilities)
        {
            NativeMethods.ContextGetSenderCapabilities(self, kind, out capabilities);
        }

        public void GetReceiverCapabilities(TrackKind kind, out IntPtr capabilities)
        {
            NativeMethods.ContextGetReceiverCapabilities(self, kind, out capabilities);
        }

        internal void BatchUpdate(IntPtr batchData)
        {
            batchUpdateFunction = batchUpdateFunction == IntPtr.Zero ? GetBatchUpdateEventFunc() : batchUpdateFunction;
            batchUpdateEventID = batchUpdateEventID == -1 ? GetBatchUpdateEventID() : batchUpdateEventID;
            VideoUpdateMethods.BatchUpdate(batchUpdateFunction, batchUpdateEventID, batchData);
        }

        internal void UpdateRendererTexture(uint rendererId, UnityEngine.Texture texture)
        {
            textureUpdateFunction = textureUpdateFunction == IntPtr.Zero ? GetUpdateTextureFunc() : textureUpdateFunction;
            VideoUpdateMethods.UpdateRendererTexture(textureUpdateFunction, texture, rendererId);
        }
    }
}
