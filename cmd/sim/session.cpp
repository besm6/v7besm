//
// Class Session: collect parameters for simulation and run the Machine instance.
// Hide all internals from user.
//
#include "session.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>

#include "machine.h"
#include "memory.h"

//
// The host environment variables handed to the simulated program, in this order.
// A guest sees a curated set rather than the whole host environment: a v7 program
// has no business with the hundreds of variables a modern shell exports, and the
// block competes for the few thousand words between 070000 and the stack guard.
//
// Values are passed through VERBATIM, PATH included.  exec() under b6sim resolves
// on the host filesystem, so rewriting PATH would hide the very directory the
// program under test was just built into.
//
// THE SEVEN B6* NAMES ARE HERE FOR ONE PROGRAM, and for the sharp end of the same
// fact.  /usr/bin/cc (task C9e) looks its sub-tools up at ABSOLUTE paths --
// /usr/bin/cpp, /usr/bin/ccom1, /usr/bin/as -- and under b6sim those resolve on the
// BUILD MACHINE, where /usr/bin/as is very likely a real assembler for some other
// architecture.  The per-tool overrides are the driver's own answer to that and
// are checked ahead of the search, so a test points them at the staged BESM-6
// programs; without them on this list the guest would never see them.  Compare
// cmd/sh/test/run-sh-test.sh, which meets the same hazard with PATH and answers it
// by copying ./echo in beside the script.
//
// MANPATH is here for /usr/bin/man (task C25b) and for PAGER's reason: the program is
// drivable by hand under b6sim only if the manual tree can be named from outside, its
// default /usr/man being the BUILD MACHINE's under this simulator.  No test needs it --
// run-prog-test.sh runs `env -i' and every case passes -M instead.
//
// B6YACCPAR and B6LEXFORM are the same hazard again, for /usr/bin/yacc and
// /usr/bin/lex: each copies a skeleton from an absolute path of the IMAGE's --
// /usr/lib/yaccpar, /usr/lib/lex/ncform -- which under b6sim is the build machine's.
// The rootfs_yacc_*/rootfs_lex_* agreement tests are what need them.  B6CCOMERR is
// ccom's and its passes', for their error texts in /usr/lib/ccom.err; ccom_self needs it.
//
// LINES and COLUMNS are the screen size: this kernel has no TIOCGWINSZ, so they are the only
// channel more(1), novi(1) and manview(1) have for it.
static const char *const ENV_WHITELIST[] = {
    "LANG",  "LC_ALL", "TERM",      "SHELL",     "PATH",  "HOME",
    "USER",  "LOGNAME", "TMPDIR",   "EDITOR",    "PAGER", "MANPATH",
    "MAKEFLAGS", "LINES",   "COLUMNS",
    "B6CPP", "B6PARSE", "B6LOWER",  "B6CODEGEN", "B6AS",  "B6LD",
    "B6CCOM",  "B6CCOM1", "B6CCOM2",
    "B6YACCPAR", "B6LEXFORM", "B6CCOMERR",
};

//
// Build the guest's envp: "NAME=value" for each whitelisted variable the host
// has set, skipping the rest.
//
static std::vector<std::string> build_envp()
{
    std::vector<std::string> envp;
    for (const char *name : ENV_WHITELIST) {
        const char *value = ::getenv(name);
        if (value != nullptr)
            envp.push_back(std::string(name) + "=" + value);
    }
    return envp;
}

//
// Internal implementation of the simulation session, hidden from user.
//
class Session::Hidden {
private:
    Memory memory;
    Machine machine{ memory };

    // A name of the a.out program to run.
    std::string program_file;

    // The guest's argv: the program file itself, then whatever followed it on
    // the command line.
    std::vector<std::string> program_args;

    // Status of the simulation.
    int exit_status{ EXIT_SUCCESS };

public:
    //
    // Get status of simulation: either EXIT_SUCCESS (0) or
    // EXIT_FAILURE in case of errors.
    //
    int get_exit_status() const { return exit_status; }

    //
    // Set name of the a.out program to run.
    //
    void set_program_file(const char *filename)
    {
        if (!program_file.empty()) {
            std::cerr << sim_progname << ": error: too many program files: " << filename << std::endl;
            ::exit(EXIT_FAILURE);
        }
        program_file = filename;
        program_args.push_back(filename); // argv[0]
    }

    const std::string &get_program_file() const { return program_file; }

    //
    // Append one argument for the simulated program (argv[1] and up).
    //
    void add_program_arg(const char *arg) { program_args.push_back(arg); }

    //
    // Load and run the a.out program.
    //
    void run()
    {
        try {
            // Start the program the same way a guest exec() would, so the one
            // argument block at 070000 is built by the one piece of code.
            machine.exec(program_file, program_args, build_envp());
            machine.run();
            machine.finish();

            // Propagate the program's own _exit() status.
            exit_status = machine.get_exit_status();
        } catch (const std::exception &ex) {
            // Print exception message.
            std::cerr << sim_progname << ": error: " << ex.what() << std::endl;
            exit_status = EXIT_FAILURE;
        } catch (...) {
            // Assuming the exception message already printed.
            exit_status = EXIT_FAILURE;
        }
    }

    //
    // Finish simulation.
    // Close trace files.
    //
    static void finish()
    {
        // Finish the trace output.
        Machine::close_trace();
    }

    //
    // Enable verbose mode.
    // Print more details to the trace log, and the periodic progress
    // message on stderr; both are off by default.
    //
    void set_verbose(bool on)
    {
        machine.set_verbose(on);
        machine.enable_progress_message(on);
    }

    //
    // Print the program exit status as a signed integer (--status option).
    //
    void set_report_status(bool on) { machine.set_report_status(on); }

    //
    // Enable trace log to stdout.
    //
    static void set_debug(bool on)
    {
        if (on) {
            Machine::set_debug(true);
        } else {
            Machine::close_trace();
        }
    }

    //
    // Enable trace log to the specified file.
    //
    static void set_trace_file(const char *filename)
    {
        Machine::redirect_trace(filename);
        Machine::get_trace_stream() << "BESM-6 Simulator (b6sim) Version: " << VERSION_STRING
                                    << "\n";
    }

    //
    // Fail after the specified number of instructions.
    //
    void set_limit(uint64_t count) { machine.set_limit(count); }

    //
    // Backdoor access to DRAM memory.
    // No tracing.
    //
    void mem_write(const Words &input, uint64_t addr) { memory.write_words(input, addr); }

    void mem_read(Words &output, unsigned nrows, uint64_t addr)
    {
        memory.read_words(output, nrows, addr);
    }
};

//
// Instaltiate the Session object.
// Allocate the internal implementation.
//
Session::Session() : internal(std::make_unique<Session::Hidden>())
{
}

//
// Destructor: implicitly delete the hidden object.
//
Session::~Session() = default;

//
// Set name of the a.out program to run.
//
void Session::set_program_file(const char *filename)
{
    internal->set_program_file(filename);
}

//
// Append one argument for the simulated program.
//
void Session::add_program_arg(const char *arg)
{
    internal->add_program_arg(arg);
}

const std::string &Session::get_program_file()
{
    return internal->get_program_file();
}

//
// Get status of simulation: either EXIT_SUCCESS (0) or
// EXIT_FAILURE in case of errors.
//
int Session::get_exit_status()
{
    return internal->get_exit_status();
}

//
// Run simulation session with given parameters.
//
void Session::run()
{
    internal->run();
}

//
// Finish simulation.
//
void Session::finish()
{
    internal->finish();
}

//
// Enable a trace log to stdout or to the specified file.
//
void Session::set_debug(bool on)
{
    internal->set_debug(on);
}

void Session::set_trace_file(const char *filename)
{
    internal->set_trace_file(filename);
}

//
// Enable verbose mode.
//
void Session::set_verbose(bool on)
{
    internal->set_verbose(on);
}

//
// Print the program exit status as a signed integer.
//
void Session::set_report_status(bool on)
{
    internal->set_report_status(on);
}

//
// Fail after the specified number of instructions.
//
void Session::set_limit(uint64_t count)
{
    internal->set_limit(count);
}

//
// Query the default limit of instructions.
//
uint64_t Session::get_default_limit()
{
    return Machine::get_default_limit();
}

//
// Get the number of simulated instructions.
//
uint64_t Session::get_instr_count()
{
    return Machine::get_instr_count();
}

//
// Get version of the simulator.
//
const char *Session::get_version()
{
    // Return string, obtained from CMakeLists.txt.
    return VERSION_STRING;
}

//
// Access to DRAM memory.
//
void Session::mem_write(const Words &input, unsigned addr)
{
    internal->mem_write(input, addr);
}

void Session::mem_read(Words &output, unsigned nrows, unsigned addr)
{
    internal->mem_read(output, nrows, addr);
}
