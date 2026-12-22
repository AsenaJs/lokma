/** The cases of `test/internal/bindgen.test.ts` that need more than the generator and the engine, and what they need. */
export const notApplicable: Record<string, string> = {
  "imported classes as arguments": "SocketAddress and BlockList are in Rust",
  'a string or a buffer, as bytes > from: "blob" takes an output of Bun.build() as the Blob that it holds':
    "Bun.build()",
  'a string or a buffer, as bytes > held: "pinned" is read by another thread, after JavaScript ran':
    "PinnedBytes in Rust pins the buffer, and calls the unit buffer for it",
  "classes > a heap snapshot names the internal fields": "heap snapshots",
  "classes > TestNote > creating objects with a large estimated_size triggers GC":
    "a collection that memory reported by native code asks for: reference counting frees these objects at once",
  "classes > TestRefCountedNote > creating objects with a large estimated_size triggers GC":
    "a collection that memory reported by native code asks for: reference counting frees these objects at once",
  "classes > what the classes of the Web APIs use": "Headers, URL, MIMEType and Bun.serve() are in Rust",
  "classes > refCounted > does not leak the struct when the script is terminated as the constructor returns": "node:vm",
};
