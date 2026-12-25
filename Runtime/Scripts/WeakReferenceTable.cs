using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;

namespace Unity.WebRTC
{
    /// <summary>
    /// The wrappers of native objects by native pointer.
    /// </summary>
    /// <remarks>
    /// A wrapper that has been garbage collected keeps its entry until it is disposed on the main thread or until a
    /// newer wrapper of the same native object takes its place. Native threads read the table too.
    /// </remarks>
    internal class WeakReferenceTable
    {
        private readonly Dictionary<IntPtr, WeakReference> m_table = new Dictionary<IntPtr, WeakReference>();

        /// <summary>
        /// The wrapper of a native object. Null if there is none or if it has been garbage collected.
        /// </summary>
        public object this[IntPtr key]
        {
            get
            {
                lock (m_table)
                {
                    return m_table.TryGetValue(key, out var reference) ? reference.Target : null;
                }
            }
        }

        public ICollection CopiedValues
        {
            get
            {
                lock (m_table)
                {
                    return m_table.Values.Select(reference => reference.Target).ToArray();
                }
            }
        }

        public void Add(IntPtr key, object value)
        {
            lock (m_table)
            {
                if (this[key] != null)
                    throw new ArgumentException($"{key} already has a wrapper.");
                m_table[key] = new WeakReference(value);
            }
        }

        /// <summary>
        /// Whether a wrapper is responsible for its native object. False if a newer wrapper has taken its place.
        /// </summary>
        public bool Owns(IntPtr key, object value)
        {
            lock (m_table)
            {
                if (!m_table.TryGetValue(key, out var reference))
                    return false;
                // Null when the finalizer of the wrapper has run.
                var owner = reference.Target;
                return owner == null || owner == value;
            }
        }

        /// <summary>
        /// Removes a wrapper. Returns false if it is not responsible for its native object.
        /// </summary>
        public bool Remove(IntPtr key, object value)
        {
            lock (m_table)
            {
                return Owns(key, value) && m_table.Remove(key);
            }
        }

        public bool TryGetValue<T>(IntPtr key, out T value) where T : class
        {
            value = this[key] as T;
            return value != null;
        }

        public bool ContainsKey(IntPtr key)
        {
            lock (m_table)
            {
                return m_table.ContainsKey(key);
            }
        }

        public void Clear()
        {
            lock (m_table)
            {
                m_table.Clear();
            }
        }
    }
}
