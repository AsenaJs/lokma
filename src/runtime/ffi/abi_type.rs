//! `ABIType`, the FFI C type of a parameter or result, and its names. Kept in step with `FfiType` in
//! `src/quickjs/glue/ffi.c` and with `FFIType` in `src/js/bun/ffi.ts`.

#[repr(i32)]
#[derive(Copy, Clone, PartialEq, Eq, Debug)]
pub(crate) enum ABIType {
    Char = 0,

    Int8T = 1,
    Uint8T = 2,

    Int16T = 3,
    Uint16T = 4,

    Int32T = 5,
    Uint32T = 6,

    Int64T = 7,
    Uint64T = 8,

    Double = 9,
    Float = 10,

    Bool = 11,

    Ptr = 12,

    Void = 13,

    CString = 14,

    I64Fast = 15,
    U64Fast = 16,

    Function = 17,
    NapiEnv = 18,
    NapiValue = 19,
    Buffer = 20,
    BufferLength = 21,
}

bun_core::comptime_string_map! {
    /// String-to-tag lookup table for `args:`/`returns:`
    /// option parsing. Associated `static` items aren't allowed in Rust, so the
    /// table lives at module scope and is re-exposed as `ABIType::LABEL` so callers
    /// can keep using `ABIType::LABEL.get(...)` (auto-deref handles the reference).
    pub(crate) static ABI_TYPE_LABEL: ABIType = {
    b"bool" => ABIType::Bool,
    b"c_int" => ABIType::Int32T,
    b"c_uint" => ABIType::Uint32T,
    b"char" => ABIType::Char,
    b"char*" => ABIType::Ptr,
    b"double" => ABIType::Double,
    b"f32" => ABIType::Float,
    b"f64" => ABIType::Double,
    b"float" => ABIType::Float,
    b"i16" => ABIType::Int16T,
    b"i32" => ABIType::Int32T,
    b"i64" => ABIType::Int64T,
    b"i8" => ABIType::Int8T,
    b"int" => ABIType::Int32T,
    b"int16_t" => ABIType::Int16T,
    b"int32_t" => ABIType::Int32T,
    b"int64_t" => ABIType::Int64T,
    b"int8_t" => ABIType::Int8T,
    b"isize" => ABIType::Int64T,
    b"u16" => ABIType::Uint16T,
    b"u32" => ABIType::Uint32T,
    b"u64" => ABIType::Uint64T,
    b"u8" => ABIType::Uint8T,
    b"uint16_t" => ABIType::Uint16T,
    b"uint32_t" => ABIType::Uint32T,
    b"uint64_t" => ABIType::Uint64T,
    b"uint8_t" => ABIType::Uint8T,
    b"usize" => ABIType::Uint64T,
    b"size_t" => ABIType::Uint64T,
    b"buffer" => ABIType::Buffer,
    b"buffer_length" => ABIType::BufferLength,
    b"buffer_bytelength" => ABIType::BufferLength,
    b"void*" => ABIType::Ptr,
    b"ptr" => ABIType::Ptr,
    b"pointer" => ABIType::Ptr,
    b"void" => ABIType::Void,
    b"cstring" => ABIType::CString,
    b"i64_fast" => ABIType::I64Fast,
    b"u64_fast" => ABIType::U64Fast,
    b"function" => ABIType::Function,
    b"callback" => ABIType::Function,
    b"fn" => ABIType::Function,
    b"napi_env" => ABIType::NapiEnv,
    b"napi_value" => ABIType::NapiValue,
    };
}

static C_TYPES: [&[u8]; 22] = [
    b"char",
    b"signed char",
    b"unsigned char",
    b"short",
    b"unsigned short",
    b"int",
    b"unsigned int",
    b"long long",
    b"unsigned long long",
    b"double",
    b"float",
    b"_Bool",
    b"void *",
    b"void",
    b"void *",
    b"long long",
    b"unsigned long long",
    b"void *",
    b"void *",
    b"long long",
    b"void *",
    b"unsigned long long",
];

impl ABIType {
    pub(crate) const MAX: i32 = ABIType::NapiValue as i32;

    /// See [`ABI_TYPE_LABEL`].
    pub(crate) const LABEL: &'static __ComptimeStringMap_ABI_TYPE_LABEL = &ABI_TYPE_LABEL;

    /// Returns `None` for out-of-range discriminants.
    #[inline]
    pub(crate) const fn from_int(n: i32) -> Option<Self> {
        Some(match n {
            0 => Self::Char,
            1 => Self::Int8T,
            2 => Self::Uint8T,
            3 => Self::Int16T,
            4 => Self::Uint16T,
            5 => Self::Int32T,
            6 => Self::Uint32T,
            7 => Self::Int64T,
            8 => Self::Uint64T,
            9 => Self::Double,
            10 => Self::Float,
            11 => Self::Bool,
            12 => Self::Ptr,
            13 => Self::Void,
            14 => Self::CString,
            15 => Self::I64Fast,
            16 => Self::U64Fast,
            17 => Self::Function,
            18 => Self::NapiEnv,
            19 => Self::NapiValue,
            20 => Self::Buffer,
            21 => Self::BufferLength,
            _ => return None,
        })
    }

    /// The name of the type in the C that TinyCC compiles.
    pub(crate) fn c_type(self) -> &'static [u8] {
        C_TYPES[self as usize]
    }
}
