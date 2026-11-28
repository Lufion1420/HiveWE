#pragma once

#include <optional>

/// "HiveWE --qa-test-stub <command>...": the harmless stand-in for a test program that --qa-test-map-check starts. It opens no window
/// and uses nothing of HiveWE. The commands run in order, any other argument is ignored (but listed by "report="):
///   report=<file>     write the arguments, the working folder and the console state to <file> (UTF-8)
///   print=<text>      print a line
///   flood=<MiB>       print that much binary data without any newline
///   sleep=<ms>        wait, 60 s at most
///   waitfile=<file>   wait until the file exists, 60 s at most
///   waitparent=<pid>  wait until that process has ended, 60 s at most
///   mark=<file>       write <file>, with the number of failed prints
///   exit=<code>       the exit code (default 0)
/// Returns the exit code.
int run_qa_test_stub();

/// The stand-in for Node.js, which is started with the arguments of a project run instead of "--qa-test-stub": a copy of HiveWE named
/// node.exe with a file "node.exe.qa-stub" beside it, which holds the commands above, one per line (UTF-8). The arguments are only listed
/// by "report=". Empty when this program is not such a copy: HiveWE then starts as usual.
std::optional<int> run_qa_node_stub();
