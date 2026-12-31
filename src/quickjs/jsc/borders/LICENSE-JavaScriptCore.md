# Notices of the files of JavaScriptCore that lists were taken from

The lists named in `README.md`, "Taken out of JSC by a script", come from these files of WebKit (commit 84806acd06f6). Their notices are kept here word for word and go with every copy, in source and in what is shipped.

## Text 1

| File in `Source/JavaScriptCore` | Copyright |
|---|---|
| `runtime/JSBigInt.cpp` | Copyright (C) 2017 Caio Lima <ticaiolima@gmail.com><br>Copyright (C) 2017-2024 Apple Inc. All rights reserved. |
| `dfg/DFGSpeculativeJIT64.cpp` | Copyright (C) 2011-2024 Apple Inc. All rights reserved. |
| `dfg/DFGSpeculativeJIT.cpp` | Copyright (C) 2011-2025 Apple Inc. All rights reserved. |
| `runtime/AtomicsObject.h` | Copyright (C) 2016-2022 Apple Inc. All rights reserved. |
| `jit/JITOperations.h` | Copyright (C) 2013-2024 Apple Inc. All rights reserved. |
| `dfg/DFGOperations.h` | Copyright (C) 2011-2024 Apple Inc. All rights reserved. |
| `ftl/FTLOperations.h` | Copyright (C) 2014-2020 Apple Inc. All rights reserved. |
| `dfg/DFGOSRExit.h` | Copyright (C) 2011-2021 Apple Inc. All rights reserved. |
| `ftl/FTLOSRExitCompiler.h` | Copyright (C) 2013 Apple Inc. All rights reserved. |
| `b3/B3Operations.h` | Copyright (C) 2025 Apple Inc. All rights reserved. |
| `yarr/YarrJIT.cpp` | Copyright (C) 2009-2026 Apple Inc. All rights reserved.<br>Copyright (C) 2019-2026 the V8 project authors. All rights reserved. |
| `lol/LOLJITOperations.h` | Copyright (C) 2026 Apple Inc. All rights reserved. |
| `runtime/Intrinsic.h` | Copyright (C) 2011-2017 Apple Inc. All rights reserved. |
| `dfg/DFGByteCodeParser.cpp` | Copyright (C) 2011-2022 Apple Inc. All rights reserved. |
| `dfg/DFGNodeType.h` | Copyright (C) 2012-2021 Apple Inc. All rights reserved. |
| `dfg/DFGClobberize.h` | Copyright (C) 2013-2021 Apple Inc. All rights reserved. |
| `dfg/DFGDoesGC.cpp` | Copyright (C) 2014-2021 Apple Inc. All rights reserved. |
| `dfg/DFGMayExit.cpp` | Copyright (C) 2014-2016 Apple Inc. All rights reserved. |
| `dfg/DFGSafeToExecute.h` | Copyright (C) 2013-2021 Apple Inc. All rights reserved. |
| `dfg/DFGClobbersExitState.cpp` | Copyright (C) 2015 Apple Inc. All rights reserved. |
| `jit/JITThunks.h` | Copyright (C) 2012-2023 Apple Inc. All rights reserved. |
| `bytecode/BytecodeList.rb` | Copyright (C) 2018-2026 Apple Inc. All rights reserved. |
| `runtime/ErrorType.h` | Copyright (C) 2019 Apple Inc. All rights reserved. |
| `runtime/OptionsList.h` | Copyright (C) 2019-2026 Apple Inc. All rights reserved. |
| `b3/B3AbstractHeapRepository.h` | Copyright (C) 2013-2018 Apple Inc. All rights reserved. |
| `b3/B3Opcode.h` | Copyright (C) 2015-2017 Apple Inc. All rights reserved. |
| `ftl/FTLOutput.h` | Copyright (C) 2013-2024 Apple Inc. All rights reserved. |
| `b3/testb3.h` (operand lists of the unit shell) | Copyright (C) 2019-2022 Apple Inc. All rights reserved. |
| `runtime/MathCommon.h` | Copyright (C) 2015-2023 Apple Inc. All rights reserved. |
| `runtime/TypeofType.h` | Copyright (C) 2015 Apple Inc. All rights reserved. |
| `dfg/DFGUseKind.h` | Copyright (C) 2013-2025 Apple Inc. All rights reserved. |
| `dfg/DFGUseKind.cpp` | Copyright (C) 2013-2020 Apple Inc. All rights reserved. |
| `dfg/DFGArrayMode.h` | Copyright (C) 2012-2015 Apple Inc. All rights reserved. |
| `bytecode/ArrayProfile.h` | Copyright (C) 2012-2022 Apple Inc. All rights reserved. |
| `bytecode/ArrayProfile.cpp` | Copyright (C) 2012-2018 Apple Inc. All rights reserved. |
| `bytecode/BytecodeIntrinsicRegistry.h` | Copyright (C) 2015 Yusuke Suzuki <utatane.tea@gmail.com>.<br>Copyright (C) 2016-2023 Apple Inc. All rights reserved. |
| `bytecode/LinkTimeConstant.h` | Copyright (C) 2019 Apple Inc. All rights reserved. |
| `builtins/ArrayConstructor.js` | Copyright (C) 2015, 2016 Apple Inc. All rights reserved. |
| `builtins/ArrayIteratorPrototype.js` | Copyright (C) 2015 Yusuke Suzuki <utatane.tea@gmail.com>.<br>Copyright (C) 2016 Apple Inc. All rights reserved. |
| `builtins/ArrayPrototype.js` | Copyright (C) 2014-2017 Apple Inc. All rights reserved.<br>Copyright (C) 2015 Yusuke Suzuki <utatane.tea@gmail.com>. |
| `builtins/DisposableStackPrototype.js` | Copyright (C) 2025 Sosuke Suzuki <aosukeke@gmail.com>. |
| `builtins/IteratorHelpers.js` | Copyright (C) 2016 Apple Inc. All rights reserved. |
| `builtins/JSIteratorConstructor.js` | Copyright (C) 2024 Sosuke Suzuki <aosukeke@gmail.com>.<br>Copyright (C) 2024 Apple Inc. All rights reserved. |
| `builtins/ProxyHelpers.js` | Copyright (C) 2022 Apple Inc. All rights reserved. |
| `runtime/SmallStrings.h` | Copyright (C) 2008-2021 Apple Inc. All rights reserved. |

```text
Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## Additional attributions in `runtime/JSBigInt.cpp`

The file also carries the following references for parts of its implementation. The border tables contain no BigInt arithmetic implementation.

```text
Parts of the implementation below:

Copyright 2017-2021 the V8 project authors. All rights reserved.
Use of this source code is governed by a BSD-style license that can be
found in the LICENSE file.


Copyright (c) 2014 the Dart project authors.  Please see the AUTHORS file [1]
for details. All rights reserved. Use of this source code is governed by a
BSD-style license that can be found in the LICENSE file [2].

[1] https://github.com/dart-lang/sdk/blob/master/AUTHORS
[2] https://github.com/dart-lang/sdk/blob/master/LICENSE

Copyright 2009 The Go Authors. All rights reserved.
Use of this source code is governed by a BSD-style
license that can be found in the LICENSE file [3].

[3] https://golang.org/LICENSE
```

## Text 2

| File in `Source/JavaScriptCore` | Copyright |
|---|---|
| `bytecode/JumpTable.h` | Copyright (C) 2008-2021 Apple Inc. All rights reserved.<br>Copyright (C) 2008 Cameron Zwarich <cwzwarich@uwaterloo.ca> |
| `bytecode/CodeBlock.h` | Copyright (C) 2008-2025 Apple Inc. All rights reserved.<br>Copyright (C) 2008 Cameron Zwarich <cwzwarich@uwaterloo.ca> |
| `bytecode/ValueProfile.h` | Copyright (C) 2011-2023 Apple Inc. All rights reserved. |
| `runtime/VM.cpp` | Copyright (C) 2008-2025 Apple Inc. All rights reserved. |
| `bytecode/Opcode.h` | Copyright (C) 2008-2021 Apple Inc. All rights reserved.<br>Copyright (C) 2008 Cameron Zwarich <cwzwarich@uwaterloo.ca> |
| `bytecode/SpeculatedType.h` | Copyright (C) 2011-2020 Apple Inc. All rights reserved. |
| `bytecode/SpeculatedType.cpp` | Copyright (C) 2011-2022 Apple Inc. All rights reserved. |

```text
Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

1.  Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
2.  Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.
3.  Neither the name of Apple Inc. ("Apple") nor the names of
    its contributors may be used to endorse or promote products derived
    from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## Text 3

| File in `Source/JavaScriptCore` | Copyright |
|---|---|
| `parser/ParserModes.h` | Copyright (C) 2012-2013, 2015-2016 Apple Inc. All rights reserved. |
| `b3/air/AirOpcode.opcodes` | Copyright (C) 2015-2017 Apple Inc. All rights reserved. |
| `runtime/Microtask.h` | Copyright (C) 2014 Apple Inc. All rights reserved. |

```text
Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
THE POSSIBILITY OF SUCH DAMAGE.
```

## WTF sources from WebKit at `84806acd06f62e0e9663395821c8e199f5f70d55`

`Source/WTF/wtf/BitVector.h`

```text
Copyright (C) 2011-2023 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/Lock.h`

```text
Copyright (C) 2015-2019 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/LockAlgorithmInlines.h`

```text
Copyright (C) 2015-2019 Apple Inc. All rights reserved.
Copyright (C) 2026 Igalia S.L.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/Condition.h`

```text
Copyright (C) 2015-2016 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/ParkingLot.cpp`

```text
Copyright (C) 2015-2016, 2026 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/threads/Signals.h`, `Source/WTF/wtf/threads/Signals.cpp`

```text
Copyright (C) 2017-2024 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## WTF sources from oven-sh/WebKit at `2835cb4ec3883183e65e556c213ca99840a0697c`

`Source/WTF/wtf/Threading.h`

```text
Copyright (C) 2007-2020 Apple Inc. All rights reserved.
Copyright (C) 2007 Justin Haygood <jhaygood@reaktix.com>
Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
Copyright (C) 2026 Igalia S.L.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

1.  Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
2.  Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.
3.  Neither the name of Apple Inc. ("Apple") nor the names of
    its contributors may be used to endorse or promote products derived
    from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/posix/ThreadingPOSIX.cpp`

```text
Copyright (C) 2007, 2009, 2015 Apple Inc. All rights reserved.
Copyright (C) 2007 Justin Haygood <jhaygood@reaktix.com>
Copyright (C) 2011 Research In Motion Limited. All rights reserved.
Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
Copyright (C) 2026 Igalia S.L.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

1.  Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
2.  Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.
3.  Neither the name of Apple Inc. ("Apple") nor the names of
    its contributors may be used to endorse or promote products derived
    from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/ThreadMessage.h`

```text
Copyright (C) 2017 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`Source/WTF/wtf/PlatformRegisters.h`

```text
Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
Copyright (C) 2019-2022 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY GOOGLE, INC. ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
