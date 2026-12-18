# Third-party notices

This project is licensed under the GNU General Public License v3.0 (GPL-3.0);
see [LICENSE](LICENSE).

It is built with the **Resona SDK** (Copyright (c) 2026 Livtra Technology Co.,
Ltd.), licensed under GPL-3.0. Effects and Apps built with the SDK are covered
by the GPL-3.0 as well.

## ChowCentaur

The DSP in `src/dsp.cpp` is a mono, heap-free port of the "Traditional" mode of
**ChowCentaur** (<https://github.com/jatinchowdhury18/KlonCentaur>), Copyright
(c) 2020, jatinchowdhury18, distributed under the BSD 3-Clause License. The
full license text is reproduced in
[LICENSE-ChowCentaur](LICENSE-ChowCentaur) and below:

> BSD 3-Clause License
>
> Copyright (c) 2020, jatinchowdhury18
> All rights reserved.
>
> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions are met:
>
> 1. Redistributions of source code must retain the above copyright notice, this
>    list of conditions and the following disclaimer.
> 2. Redistributions in binary form must reproduce the above copyright notice,
>    this list of conditions and the following disclaimer in the documentation
>    and/or other materials provided with the distribution.
> 3. Neither the name of the copyright holder nor the names of its
>    contributors may be used to endorse or promote products derived from
>    this software without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
> AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
> IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
> DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
> FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
> DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
> SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
> CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
> OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
> OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

The Wright omega approximation is based on Stefano D'Angelo's `omega.h`
(<https://github.com/Chowdhury-DSP/chowdsp_utils>), distributed under the MIT
License:

> Copyright (C) 2019 Stefano D'Angelo
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in
> all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
> THE SOFTWARE.

## JUCE

The polyphase oversampling design and coefficients follow JUCE 6.1's
`juce::dsp::Oversampling` / `FilterDesign` (Copyright (c) Raw Material Software
Limited), which is offered under GPL-3.0 or a commercial license. This project
is distributed under GPL-3.0; the full license text is in [LICENSE](LICENSE).
