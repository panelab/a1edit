# Third-party files

- `onnxruntime_c_api.h`: ONNX Runtime's C API header, version 1.22.0, from
  the `onnxruntime-linux-x64-1.22.0.tgz` release
  (https://github.com/microsoft/onnxruntime/releases/tag/v1.22.0).
  Copyright (c) Microsoft Corporation, MIT License. Only the header is
  here: `onnxrt.cpp` loads the runtime library at run time and asks for
  API version 16, so runtimes from 1.16 on work.
