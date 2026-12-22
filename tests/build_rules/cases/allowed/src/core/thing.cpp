#include "core/thing.h"
  #  include   <core/thing.h>
#include<vector>
// #include <QString> and QTextEdit in a comment are not uses.
/* Nor here:
#include <QString>
QTextCursor */
#include <string> // QTextDocument
namespace {
const char* const name = "QTextDocument; [ // /* \" QTextEdit";
const char quote = '"';
} // namespace
int main_thing(int values[]) {
    return values[0] + static_cast<int>(std::string(name).size()) + quote;
}
