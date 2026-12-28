# The Online Judge invokes these commands through "make test".
# BUILD builds the C++ compiler and supplies the RV32 runtime assembly.

BUILD = cmake -S . -B target/cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF && \
    cmake --build target/cmake --target rx_compiler_cli --parallel 2 && \
    ( : > {runtime}; \
      if command -v clang-22 >/dev/null 2>&1; then \
          clang-22 --target=riscv32-unknown-none-elf -march=rv32im -mabi=ilp32 \
              -O2 -fno-builtin -S compiler/src/ir/runtime.c -o {runtime} || exit 1; \
      else \
          cp compiler/src/ir/runtime_rv32.s {runtime}; \
      fi; \
    )

# The C++ compiler is used for semantic, IR, and codegen tests.
# Exit 0 to accept {source}, 1 to reject {source}.
SEMANTIC = target/cmake/rx_compiler_cli {source}

# IR uses the C++ IRGenerator and IRPrinter.
IR = target/cmake/rx_compiler_cli --stage ir {source} -o {output}

# Codegen uses the native C++ backend.
CODEGEN = target/cmake/rx_compiler_cli --stage codegen {source} -o {output}

RUN = xmake run -P vendor/REIMU reimu --memory=256M --stack=1M \
    -f {output},{runtime} -o {stdout} -p {profile} 1>&2
