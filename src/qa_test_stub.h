#pragma once

/// "HiveWE --qa-test-stub <command>...": the harmless stand-in for a test program that --qa-test-map-check starts. It opens no window
/// and uses nothing of HiveWE. The commands run in order, any other argument is ignored (but listed by "report="):
///   report=<file>     write the arguments, the working folder and the console state to <file> (UTF-8)
///   print=<text>      print a line
///   flood=<MiB>       print that much binary data without any newline
///   sleep=<ms>        wait, 30 s at most
///   waitfile=<file>   wait until the file exists, 30 s at most
///   waitparent=<pid>  wait until that process has ended, 30 s at most
///   mark=<file>       write <file>, with the number of failed prints
///   exit=<code>       the exit code (default 0)
/// Returns the exit code.
int run_qa_test_stub();
