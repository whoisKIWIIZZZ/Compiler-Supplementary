#pragma once
#include "ast.h"
#include "token.h"

// files[0] 是命令行入口. 依赖先于引用方进入合并后的 Unit.
Unit* load_program(SourceManager& sources, const vector<Token>& root, Diagnostics& diags,
                   ostream* dependencies);
