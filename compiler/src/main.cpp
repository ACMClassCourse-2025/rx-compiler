#include "antlr4-runtime.h"
#include "RxLexer.h"
#include "RxParser.h"

#include "rx/frontend/astbuilder.hpp"
#include "rx/semantic/checker.hpp"
#include "rx/ir/generator.hpp"
#include "rx/ir/printer.hpp"
#include "rx/codegen/codegen.hpp"

#include <cstddef>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace {

class SyntaxErrorListener final : public antlr4::BaseErrorListener {
public:
    void syntaxError(
        antlr4::Recognizer*,
        antlr4::Token*,
        std::size_t line,
        std::size_t column,
        const std::string& message,
        std::exception_ptr
    ) override {
        has_error_ = true;
        std::cerr << line << ':' << column + 1 << ": " << message << '\n';
    }

    [[nodiscard]] bool hasError() const noexcept {
        return has_error_;
    }

private:
    bool has_error_ = false;
};

}  // namespace

int main(int argc, char* argv[]) {
    std::string stage = "semantic";
    std::string source_path;
    std::string output_path;

    if (argc == 2) {
        source_path = argv[1];
    } else if (argc == 6 && std::string(argv[1]) == "--stage" &&
               std::string(argv[4]) == "-o") {
        stage = argv[2];
        if (stage != "ir" && stage != "codegen") {
            std::cerr << "unknown compiler stage: " << stage << '\n';
            return 1;
        }
        source_path = argv[3];
        output_path = argv[5];
    } else {
        std::cerr << "usage: rx_compiler_cli <source.rx>\n"
                  << "   or: rx_compiler_cli --stage ir <source.rx> -o <output.ll>\n"
                  << "   or: rx_compiler_cli --stage codegen <source.rx> -o <output.s>\n";
        return 1;
    }

    std::ifstream file(source_path, std::ios::binary);
    if (!file) {
        std::cerr << "cannot open source file: " << source_path << '\n';
        return 1;
    }

    const std::string source = std::string(
        std::istreambuf_iterator<char>{file},
        std::istreambuf_iterator<char>{}
    );

    try {
        antlr4::ANTLRInputStream input(source);
        RxLexer lexer(&input);
        SyntaxErrorListener errors;
        lexer.removeErrorListeners();
        lexer.addErrorListener(&errors);

        antlr4::CommonTokenStream tokens(&lexer);
        RxParser parser(&tokens);
        parser.removeErrorListeners();
        parser.addErrorListener(&errors);

        auto* syntax_tree = parser.crate();
        if (errors.hasError() || parser.getNumberOfSyntaxErrors() != 0) {
            return 1;
        }

        rx::frontend::AstBuilder ast_builder;
        auto program = ast_builder.build(syntax_tree);
        if (!program) {
            return 1;
        }

        rx::semantic::Checker checker;
        if (!checker.checkProgram(program)) return 1;
        if (stage == "semantic") return 0;

        rx::ir::IRGenerator ir_generator(checker.getInfo());
        rx::ir::IRModule module = ir_generator.generateProgram(*program);

        std::ofstream output(output_path, std::ios::binary);
        if (!output) {
            std::cerr << "cannot open output file: " << output_path << '\n';
            return 1;
        }

        if (stage == "ir") {
            rx::ir::IRPrinter printer(module);
            printer.print(output);
        } else {
            rx::codegen::CodeGenerator code_generator(module);
            code_generator.generate(output);
        }

        return output.good() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "compiler error: " << error.what() << '\n';
        return 1;
    }
}

