#include "Config.h"
#include "Process.h"
#include "Scheduler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#ifdef _WIN32
#include <conio.h>
#endif
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <ctime>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
    std::vector<Instruction> generateInstructions(
        const std::string& name,
        const Config& config,
        std::uint64_t memorySize
    ) {
        thread_local std::mt19937 generator(std::random_device{}());

        std::uniform_int_distribution<std::uint64_t> countDistribution(
            config.minIns, config.maxIns
        );
        std::uniform_int_distribution<int> typeDistribution(0, 7);
        std::uniform_int_distribution<int> valueDistribution(0, 100);
        std::uniform_int_distribution<int> sleepDistribution(1, 3);
        const std::vector<std::string> variableNames = { "x", "y", "z" };
        std::uniform_int_distribution<std::size_t> variableDistribution(
            0, variableNames.size() - 1
        );

        const std::uint64_t dataStart =
            memorySize > 64 ? 64 : (memorySize >= 8 ? 6 : 0);
        const std::uint64_t slotCount =
            (memorySize >= dataStart + 2)
            ? (memorySize - dataStart) / 2
            : 1;
        std::uniform_int_distribution<std::uint64_t> addressSlotDistribution(
            0, slotCount - 1
        );
        auto randomAddress = [&]() -> std::uint32_t {
            if (memorySize < 2) {
                return 0;
            }
            const std::uint64_t offset =
                dataStart + addressSlotDistribution(generator) * 2;
            return static_cast<std::uint32_t>(
                std::min(offset, memorySize - 2)
            );
        };

        const std::uint64_t instructionCount =
            countDistribution(generator);
        std::vector<Instruction> instructions;

        if (instructionCount == 0) {
            return instructions;
        }

        instructions.push_back(
            Instruction::makePrint("Hello world from " + name + "!")
        );

        for (std::uint64_t index = 1; index < instructionCount; ++index) {
            const std::string& destination =
                variableNames[variableDistribution(generator)];
            const std::string& firstVariable =
                variableNames[variableDistribution(generator)];
            const std::string& secondVariable =
                variableNames[variableDistribution(generator)];

            switch (typeDistribution(generator)) {
            case 0:
                instructions.push_back(
                    Instruction::makePrintVariable(
                        "Value from: ", destination
                    )
                );
                break;

            case 1:
                instructions.push_back(
                    Instruction::makeDeclare(
                        destination, valueDistribution(generator)
                    )
                );
                break;

            case 2:
                instructions.push_back(
                    Instruction::makeAdd(
                        destination,
                        Operand(firstVariable),
                        Operand(valueDistribution(generator))
                    )
                );
                break;

            case 3:
                instructions.push_back(
                    Instruction::makeSubtract(
                        destination,
                        Operand(firstVariable),
                        Operand(secondVariable)
                    )
                );
                break;

            case 4:
                instructions.push_back(
                    Instruction::makeSleep(sleepDistribution(generator))
                );
                break;

            case 5:
                instructions.push_back(
                    Instruction::makeFor(
                        {
                            Instruction::makeAdd(
                                destination,
                                Operand(firstVariable),
                                Operand(1)
                            )
                        },
                        1
                    )
                );
                break;

            case 6:
                instructions.push_back(
                    Instruction::makeRead(destination, randomAddress())
                );
                break;

            case 7:
                instructions.push_back(
                    Instruction::makeWrite(
                        randomAddress(),
                        (valueDistribution(generator) % 2 == 0)
                            ? Operand(firstVariable)
                            : Operand(valueDistribution(generator))
                    )
                );
                break;

            default:
                break;
            }
        }

        return instructions;
    }

    std::string getProcessStatus(Process::State state) {
        switch (state) {
        case Process::READY:
            return "Ready";
        case Process::RUNNING:
            return "Running";
        case Process::WAITING:
            return "Waiting";
        case Process::FINISHED:
            return "Finished";
        default:
            return "Unknown";
        }
    }

    void sortProcesses(std::vector<std::shared_ptr<Process>>& processes) {
        std::sort(
            processes.begin(),
            processes.end(),
            [](const std::shared_ptr<Process>& first,
                const std::shared_ptr<Process>& second) {
                    return first->getPid() < second->getPid();
            }
        );
    }

    void clearConsole() {
#ifdef _WIN32
        std::system("cls");
#else
        std::cout << "\033[2J\033[H";
#endif
    }

    void printMainMenu() {
        std::cout
            << "    ______ _____ ____  ____  _____________  __\n"
            << "   / ____ / ___// __ \\/ __ \\/ ____/ ___/\\ \\/ /\n"
            << "  / /     \\__ \\/ / / / /_/ / __ / \\__ \\  \\  /\n"
            << " / /___  ___/ / /_/ / ____/ /___ ___/ /  / /\n"
            << " \\____/ /____/\\____/_/   /_____//____/  /_/ \n\n"
            << "Welcome to CSOPESY Emulator!\n\n"
            << "Developers: \n"
            << "    Hernaez, Raeka \n"
            << "    Liwanag, Ram \n"
            << "    Serrano, Paul \n"
            << "    Tamayo, Chelsea \n\n"
            << "Last updated: 12-05-2026\n\n"
            << "Type initialize to begin.\n";
    }

    void displayHelp() {
        std::cout
            << "\n========== CSOPESY COMMANDS ==========\n"
            << "initialize                 Initialize the emulator\n"
            << "help                       Display available commands\n"
            << "screen -s <name> <bytes>     Create a process with memory\n"
            << "screen -c <name> [bytes] \"<instructions>\" Create a custom process\n"
            << "  If omitted, memory is inferred from instruction addresses\n"
            << "  Instructions: PRINT, DECLARE, ADD, SUB, READ, WRITE, SLEEP, FOR\n"
            << "  Synchronization: SEMAPHORE <name> <permits>, ACQUIRE/RELEASE <name> [permits]\n"
            << "screen -r <name>            Reattach to a process\n"
            << "screen -ls                  List all processes\n"
            << "scheduler-start             Start automatic process generation\n"
            << "scheduler-test              Alias for scheduler-start\n"
            << "scheduler-stop              Stop automatic process generation\n"
            << "report-util                 Generate the utilization report\n"
            << "cpu-util                    Show per-core utilization and queue depth\n"
            << "process-smi                 Summarize memory and process usage\n"
            << "vmstat                      Show memory and paging statistics\n"
            << "clear                       Clear the console and show banner\n"
            << "exit                        Exit the emulator\n";
    }

    bool readCommand(
        std::string& command,
        const std::string& prompt
    ) {
        command.clear();
        std::cout << prompt << std::flush;

#ifdef _WIN32
        DWORD consoleMode = 0;
        const HANDLE standardInput = GetStdHandle(STD_INPUT_HANDLE);
        if (standardInput == INVALID_HANDLE_VALUE
            || !GetConsoleMode(standardInput, &consoleMode)) {
            return static_cast<bool>(std::getline(std::cin, command));
        }

        while (true) {
            if (_kbhit()) {
                const int character = _getch();

                if (character == '\r') {
                    std::cout << '\n';
                    return true;
                }

                if (character == '\b') {
                    if (!command.empty()) {
                        command.pop_back();
                        std::cout << "\b \b" << std::flush;
                    }
                }
                else if (character == 0 || character == 224) {
                    static_cast<void>(_getch());
                }
                else if (character >= 32 && character <= 126) {
                    command += static_cast<char>(character);
                    std::cout << static_cast<char>(character) << std::flush;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
#else
        return static_cast<bool>(std::getline(std::cin, command));
#endif
    }

    void printProcessInformation(const std::shared_ptr<Process>& process);

    void renderProcessScreen(
        const std::shared_ptr<Process>& process,
        const std::string& command,
        bool showProcessInformation,
        bool showPrompt = false
    ) {
        const Process::State state = process->getState();
        const std::size_t progress = process->getCurrentInstruction();
        const std::size_t total = process->getInstructionCount();
        const std::vector<std::string> logs = process->getLogs();

        clearConsole();
        std::cout << "========== Process Screen ==========\n";
        std::cout << "Process name: " << process->getName() << '\n';
        std::cout << "ID: " << process->getPid() << '\n';
        std::cout << "Status: " << getProcessStatus(state) << '\n';
        std::cout << "\nLogs:\n";

        for (const std::string& message : logs) {
            std::cout << message << '\n';
        }

        std::cout << "\nCurrent instruction line: " << progress << '\n';
        std::cout << "Lines of code: " << total << '\n';

        if (showProcessInformation) {
            printProcessInformation(process);
        }

        std::cout << "\nCommands: process-smi, exit\n";

        if (showPrompt) {
            std::cout << "process> " << command << std::flush;
        }
    }

    void printProcessInformation(const std::shared_ptr<Process>& process) {
        std::cout << "\n========== PROCESS INFORMATION ==========\n";
        std::cout << "Process name: " << process->getName() << '\n';
        std::cout << "PID: " << process->getPid() << '\n';
        std::cout << "Status: " << getProcessStatus(process->getState()) << '\n';
        std::cout << "Current instruction: "
            << process->getCurrentInstruction() << '\n';
        std::cout << "Total instructions: "
            << process->getInstructionCount() << '\n';

        std::map<std::string, std::uint16_t> variables;

        for (const auto& variable : process->getVariables()) {
            variables.emplace(variable.first, variable.second);
        }

        std::cout << "Variables:\n";

        for (const auto& variable : variables) {
            std::cout << variable.first << " = " << variable.second << '\n';
        }
    }

    void openProcessScreen(const std::shared_ptr<Process>& process) {
        clearConsole();
        std::string command;
        bool showProcessInformation = false;
        renderProcessScreen(process, command, showProcessInformation);

        while (true) {
            if (!readCommand(command, "process> ")) {
                return;
            }

            if (command == "exit") {
                return;
            }

            if (command == "process-smi") {
                showProcessInformation = true;
                renderProcessScreen(process, "", showProcessInformation);
            }
            else {
                std::cout << "Unknown process screen command: "
                    << command << '\n';
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
            }
        }
    }

    std::string buildUtilizationReport(
        const std::vector<std::shared_ptr<Process>>& processList,
        const Scheduler& scheduler
    ) {
        std::ostringstream report;
        std::size_t runningCount = 0;
        std::size_t readyCount = 0;
        std::size_t waitingCount = 0;
        std::size_t finishedCount = 0;

        for (const std::shared_ptr<Process>& process : processList) {
            switch (process->getState()) {
            case Process::RUNNING:
                ++runningCount;
                break;
            case Process::READY:
                ++readyCount;
                break;
            case Process::WAITING:
                ++waitingCount;
                break;
            case Process::FINISHED:
                ++finishedCount;
                break;
            }
        }

        report << std::fixed << std::setprecision(1);
        report << "CPU utilization: "
            << scheduler.getCpuUtilization() << "%\n";
        report << "CPU cores used: "
            << scheduler.getUsedCoreCount() << '\n';
        report << "CPU cores available: "
            << scheduler.getAvailableCoreCount() << '\n';
        report << "CPU ticks: " << scheduler.getCpuTicks() << "\n\n";

        report << std::left << std::setw(19) << "Process Name"
            << std::right << std::setw(6) << "PID"
            << "   " << std::left << std::setw(23) << "Created"
            << std::setw(12) << "Status"
            << "Instructions\n";

        report << "---------------------------------------------------------------------------\n";

        const auto printSection = [&report, &processList](
            Process::State sectionState,
            const std::string& title
            ) {
                report << '\n' << title << " processes:\n";

                for (const std::shared_ptr<Process>& process : processList) {
                    if (process->getState() != sectionState) {
                        continue;
                    }

                    std::string statusText =
                        getProcessStatus(process->getState());
                    if (process->getState() == Process::RUNNING
                        && process->getCpuCoreId() >= 0) {
                        statusText =
                            "Core: " + std::to_string(process->getCpuCoreId());
                    }

                    report << std::left << std::setw(19) << process->getName()
                        << std::right << std::setw(6) << process->getPid()
                        << "   " << std::setw(23) << std::left
                        << process->getCreatedAt()
                        << std::setw(12) << statusText
                        << process->getCurrentInstruction() << " / "
                        << process->getInstructionCount() << '\n';
                }
            };

        printSection(Process::RUNNING, "Running");
        printSection(Process::READY, "Ready");
        printSection(Process::WAITING, "Waiting");
        printSection(Process::FINISHED, "Finished");

        report << "\nSummary:\n";
        report << "Running processes: " << runningCount << '\n';
        report << "Ready processes: " << readyCount << '\n';
        report << "Waiting processes: " << waitingCount << '\n';
        report << "Finished processes: " << finishedCount << '\n';

        return report.str();
    }

    bool parseAddress(const std::string& text, std::uint32_t& address) {
        if (text.empty() || text.front() == '-' || text.front() == '+') {
            return false;
        }
        try {
            std::size_t used = 0;
            unsigned long value = std::stoul(text, &used, 16);

            if (used != text.size() || value > 0xffffffffUL) {
                return false;
            }

            address = static_cast<std::uint32_t>(value);
            return true;
        }
        catch (...) {
            return false;
        }
    }

    Operand parseOperand(const std::string& token) {
        try {
            std::size_t used = 0;
            long long value = std::stoll(token, &used, 10);

            if (used == token.size()) {
                return Operand(static_cast<std::int64_t>(value));
            }
        }
        catch (...) {
        }

        return Operand(token);
    }

    std::vector<Instruction> parseCustomInstructions(
        const std::string& source,
        bool& valid
    ) {
        auto trim = [](std::string& text) {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                text.clear();
                return;
            }
            const auto last = text.find_last_not_of(" \t\r\n");
            text = text.substr(first, last - first + 1);
        };
        auto parseUnsignedToken = [](const std::string& text, std::uint64_t& value) {
            if (text.empty() || text.front() == '-') return false;
            try {
                std::size_t parsed = 0;
                const unsigned long long number = std::stoull(text, &parsed, 10);
                if (parsed != text.size()) return false;
                value = static_cast<std::uint64_t>(number);
                return true;
            }
            catch (...) { return false; }
        };
        auto split = [](const std::string& text, std::vector<std::string>& parts) {
            bool quoted = false;
            bool escaped = false;
            int parentheses = 0;
            int braces = 0;
            std::size_t start = 0;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (escaped) {
                    escaped = false;
                    continue;
                }
                if (quoted && c == '\\') {
                    escaped = true;
                    continue;
                }
                if (c == '"') {
                    quoted = !quoted;
                    continue;
                }
                if (quoted) {
                    continue;
                }
                if (c == '(') ++parentheses;
                else if (c == ')') --parentheses;
                else if (c == '{') ++braces;
                else if (c == '}') --braces;
                else if (c == ';' && parentheses == 0 && braces == 0) {
                    parts.push_back(text.substr(start, i - start));
                    start = i + 1;
                }
                if (parentheses < 0 || braces < 0) return false;
            }
            if (quoted || parentheses != 0 || braces != 0) return false;
            parts.push_back(text.substr(start));
            return true;
        };

        std::function<std::vector<Instruction>(const std::string&, unsigned)> parse;
        parse = [&](const std::string& text, unsigned depth) {
            std::vector<Instruction> result;
            if (depth > 3) {
                valid = false;
                return result;
            }
            std::vector<std::string> parts;
            if (!split(text, parts)) {
                valid = false;
                return result;
            }
            for (std::string part : parts) {
                trim(part);
                if (part.empty()) continue;
                std::istringstream line(part);
                std::string op;
                if (!(line >> op)) continue;
                std::string extra;
                auto exact = [&]() { return !(line >> extra); };
                if (op == "PRINT" || part.rfind("PRINT(", 0) == 0) {
                    std::string expression = part.substr(5);
                    trim(expression);
                    if (expression.empty()) { valid = false; break; }
                    if (expression.size() >= 2 && expression.front() == '(' &&
                        expression.back() == ')') {
                        expression = expression.substr(1, expression.size() - 2);
                        trim(expression);
                    }
                    bool quoted = false;
                    std::size_t plus = std::string::npos;
                    for (std::size_t i = 0; i < expression.size(); ++i) {
                        if (expression[i] == '"' && (i == 0 || expression[i - 1] != '\\'))
                            quoted = !quoted;
                        else if (expression[i] == '+' && !quoted) { plus = i; break; }
                    }
                    auto extractQuotedLiteral = [&](std::string value, bool& wasQuoted) {
                        trim(value);
                        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                            wasQuoted = true;
                            return value.substr(1, value.size() - 2);
                        }
                        wasQuoted = false;
                        return value;
                    };
                    if (plus != std::string::npos) {
                        bool prefixQuoted = false;
                        bool varQuoted = false;
                        const std::string prefix = extractQuotedLiteral(
                            expression.substr(0, plus), prefixQuoted
                        );
                        std::string variable = extractQuotedLiteral(
                            expression.substr(plus + 1), varQuoted
                        );
                        if (!varQuoted) {
                            trim(variable);
                        }
                        if (variable.empty()) { valid = false; break; }
                        result.push_back(Instruction::makePrintVariable(prefix, variable));
                    }
                    else {
                        bool wasQuoted = false;
                        const std::string value = extractQuotedLiteral(expression, wasQuoted);
                        if (wasQuoted) {
                            result.push_back(Instruction::makePrint(value));
                        }
                        else {
                            const bool identifier = !value.empty() &&
                                (std::isalpha(static_cast<unsigned char>(value.front())) || value.front() == '_') &&
                                std::all_of(value.begin(), value.end(), [](unsigned char c) {
                                    return std::isalnum(c) || c == '_';
                                });
                            result.push_back(identifier
                                ? Instruction::makePrintVariable("", value)
                                : Instruction::makePrint(value));
                        }
                    }
                }
                else if (op == "DECLARE") {
                    std::string name;
                    std::string valueText;
                    if (!(line >> name >> valueText) || !exact()) { valid = false; break; }
                    try {
                        std::size_t used = 0;
                        const long long parsedValue = std::stoll(valueText, &used, 10);
                        if (used != valueText.size()) { valid = false; break; }
                        result.push_back(Instruction::makeDeclare(
                            name, static_cast<std::int64_t>(parsedValue)));
                    }
                    catch (...) { valid = false; break; }
                }
                else if (op == "ADD" || op == "SUB" || op == "SUBTRACT") {
                    std::string destination, first, second;
                    if (!(line >> destination >> first >> second) || !exact()) { valid = false; break; }
                    result.push_back(op == "ADD"
                        ? Instruction::makeAdd(destination, parseOperand(first), parseOperand(second))
                        : Instruction::makeSubtract(destination, parseOperand(first), parseOperand(second)));
                }
                else if (op == "READ") {
                    std::string variable, addressText;
                    std::uint32_t address = 0;
                    if (!(line >> variable >> addressText) || !exact() || !parseAddress(addressText, address)) {
                        valid = false; break;
                    }
                    result.push_back(Instruction::makeRead(variable, address));
                }
                else if (op == "WRITE") {
                    std::string addressText, valueText;
                    std::uint32_t address = 0;
                    if (!(line >> addressText >> valueText) || !exact() || !parseAddress(addressText, address)) {
                        valid = false; break;
                    }
                    result.push_back(Instruction::makeWrite(address, parseOperand(valueText)));
                }
                else if (op == "SLEEP") {
                    std::uint64_t ticks = 0;
                    std::string tickText;
                    if (!(line >> tickText) || !exact() || !parseUnsignedToken(tickText, ticks)) {
                        valid = false; break;
                    }
                    result.push_back(Instruction::makeSleep(ticks));
                }
                else if (op == "FOR" || part.rfind("FOR(", 0) == 0) {
                    std::string tail = part.substr(3);
                    trim(tail);
                    if (!tail.empty() && tail.front() == '(') {
                        if (tail.back() != ')') { valid = false; break; }
                        std::string inner = tail.substr(1, tail.size() - 2);
                        trim(inner);
                        if (inner.empty() || inner.front() != '[') { valid = false; break; }
                        bool inQuotes = false;
                        bool escaped = false;
                        int brackets = 0;
                        std::size_t closeBracket = std::string::npos;
                        for (std::size_t i = 0; i < inner.size(); ++i) {
                            const char c = inner[i];
                            if (escaped) { escaped = false; continue; }
                            if (inQuotes && c == '\\') { escaped = true; continue; }
                            if (c == '"') { inQuotes = !inQuotes; continue; }
                            if (inQuotes) continue;
                            if (c == '[') ++brackets;
                            else if (c == ']') {
                                --brackets;
                                if (brackets == 0) {
                                    closeBracket = i;
                                    break;
                                }
                            }
                        }
                        if (closeBracket == std::string::npos) { valid = false; break; }
                        const std::string body = inner.substr(1, closeBracket - 1);
                        std::string rest = inner.substr(closeBracket + 1);
                        trim(rest);
                        if (rest.empty() || rest.front() != ',') { valid = false; break; }
                        std::string repeatText = rest.substr(1);
                        trim(repeatText);
                        std::uint64_t repeats = 0;
                        if (!parseUnsignedToken(repeatText, repeats)) { valid = false; break; }
                        try {
                            result.push_back(Instruction::makeFor(parse(body, depth + 1), repeats));
                        }
                        catch (...) { valid = false; break; }
                    }
                    else {
                        std::uint64_t repeats = 0;
                        std::string repeatText;
                        if (!(line >> repeatText) || !parseUnsignedToken(repeatText, repeats)) {
                            valid = false; break;
                        }
                        std::string body;
                        std::getline(line, body);
                        trim(body);
                        if (body.size() < 2 || body.front() != '{' || body.back() != '}') {
                            valid = false; break;
                        }
                        body = body.substr(1, body.size() - 2);
                        try {
                            result.push_back(Instruction::makeFor(parse(body, depth + 1), repeats));
                        }
                        catch (...) { valid = false; break; }
                    }
                }
                else if (op == "SEMAPHORE" || op == "ACQUIRE" || op == "RELEASE") {
                    std::string name;
                    std::uint64_t permits = 1;
                    if (op == "SEMAPHORE") {
                        std::string subcommand;
                        if (!(line >> subcommand)) { valid = false; break; }
                        if (subcommand == "DECLARE") {
                            std::string permitText;
                            if (!(line >> name >> permitText) || !exact()
                                || !parseUnsignedToken(permitText, permits)) {
                                valid = false; break;
                            }
                        }
                        else {
                            name = subcommand;
                            if (name.empty()) { valid = false; break; }
                            std::string permitText;
                            if (line >> permitText) {
                                if (!exact() || !parseUnsignedToken(permitText, permits)) {
                                    valid = false; break;
                                }
                            }
                            else if (!line.eof()) {
                                valid = false; break;
                            }
                        }
                        result.push_back(Instruction::makeSemaphore(Instruction::SEMAPHORE_DECLARE, name, permits));
                    }
                    else {
                        if (!(line >> name)) { valid = false; break; }
                        std::string permitText;
                        if (line >> permitText) {
                            if (!exact() || !parseUnsignedToken(permitText, permits)
                                || permits == 0) { valid = false; break; }
                        }
                        else if (!line.eof()) { valid = false; break; }
                        result.push_back(Instruction::makeSemaphore(
                            op == "ACQUIRE" ? Instruction::ACQUIRE : Instruction::RELEASE,
                            name, permits));
                    }
                }
                else { valid = false; break; }
                if (result.size() > 50) { valid = false; break; }
            }
            return result;
        };

        valid = true;
        std::vector<Instruction> result = parse(source, 0);
        std::function<std::size_t(const std::vector<Instruction>&)> count =
            [&](const std::vector<Instruction>& instructions) {
                std::size_t total = 0;
                for (const Instruction& instruction : instructions) {
                    ++total;
                    total += count(instruction.body);
                }
                return total;
            };
        if (result.empty() || count(result) > 50) valid = false;
        return result;
    }

    std::uint64_t inferMemorySize(
        const std::vector<Instruction>& instructions
    ) {
        std::uint64_t requiredBytes = 64;

        for (const Instruction& instruction : instructions) {
            if (instruction.type == Instruction::READ
                || instruction.type == Instruction::WRITE) {
                requiredBytes = std::max(
                    requiredBytes,
                    static_cast<std::uint64_t>(instruction.memoryAddress) + 2
                );
            }

            if (instruction.type == Instruction::FOR) {
                requiredBytes = std::max(
                    requiredBytes, inferMemorySize(instruction.body)
                );
            }
        }

        std::uint64_t allocation = 64;
        while (allocation < requiredBytes && allocation < 65536) {
            allocation *= 2;
        }
        return allocation;
    }

    void printProcessSmi(const Scheduler& scheduler) {
        const MemoryManager& memory = scheduler.getMemoryManager();
        memory.flushBackingStore();
        const std::uint64_t total = memory.totalBytes();
        const std::uint64_t used = memory.usedBytes();
        const double memUtil = total == 0
            ? 0.0
            : (static_cast<double>(used) * 100.0)
                / static_cast<double>(total);

        std::cout << "\n-----------------------------------------\n";
        std::cout << "| PROCESS-SMI V01.00 Driver Version: 01.00 |\n";
        std::cout << "-----------------------------------------\n";
        std::cout << std::fixed << std::setprecision(1);
        std::cout << "CPU-Util: " << scheduler.getCpuUtilization() << "%\n";
        std::cout << "Memory Usage: " << used << "B / " << total << "B\n";
        std::cout << "Memory Util: " << memUtil << "%\n";
        std::cout << "Pages Paged In: " << memory.pageIns() << '\n';
        std::cout << "Pages Paged Out: " << memory.pageOuts() << '\n';
        std::cout << "=========================================\n";
        std::cout << "Running processes and memory usage:\n";
        std::cout << "-----------------------------------------\n";

        std::vector<std::shared_ptr<Process>> processList =
            scheduler.getProcesses();
        sortProcesses(processList);

        bool anyActive = false;
        for (const auto& process : processList) {
            if (!process || process->getState() == Process::FINISHED) {
                continue;
            }

            const std::size_t residentPages =
                memory.residentPages(process->getPid());
            if (process->getState() != Process::RUNNING
                && residentPages == 0) {
                continue;
            }

            anyActive = true;
            std::cout << process->getName()
                << " " << (residentPages * memory.frameBytes()) << "B"
                << " (PID=" << process->getPid()
                << ", Virtual=" << process->getMemorySize() << "B"
                << ", Pages=" << residentPages << ")\n";
        }

        if (!anyActive) {
            std::cout << "(None)\n";
        }
        std::cout << "-----------------------------------------\n";
    }

    void printVmstat(const Scheduler& scheduler) {
        const MemoryManager& memory = scheduler.getMemoryManager();
        memory.flushBackingStore();
        std::size_t active = 0;
        std::size_t inactive = 0;

        for (const auto& process : scheduler.getProcesses()) {
            if (process->getState() == Process::FINISHED) {
                ++inactive;
            }
            else {
                ++active;
            }
        }

        const std::uint64_t totalMem = memory.totalBytes();
        const std::uint64_t usedMem = memory.usedBytes();
        const std::uint64_t freeMem = usedMem > totalMem ? 0 : totalMem - usedMem;

        std::cout << "\n========== VMSTAT ==========\n";
        std::cout << "Total memory: " << totalMem
            << " bytes\n";
        std::cout << "Used memory: " << usedMem
            << " bytes\n";
        std::cout << "Active memory: " << usedMem
            << " bytes\n";
        std::cout << "Free memory: " << freeMem
            << " bytes\n";
        std::cout << "Active processes: " << active << '\n';
        std::cout << "Inactive processes: " << inactive << '\n';
        std::cout << "Idle CPU ticks: " << scheduler.getIdleCpuTicks()
            << '\n';
        std::cout << "Active CPU ticks: " << scheduler.getActiveCpuTicks()
            << '\n';
        std::cout << "Total CPU ticks: "
            << scheduler.getIdleCpuTicks() + scheduler.getActiveCpuTicks()
            << '\n';
        std::cout << "Num paged in: " << memory.pageIns() << '\n';
        std::cout << "Num paged out: " << memory.pageOuts() << '\n';
    }
}

int main() {
    Config config;
    std::unique_ptr<Scheduler> scheduler;
    std::unordered_map<std::string, std::shared_ptr<Process>> screens;
    std::unordered_set<std::string> customProcessNames;
    std::mutex screensMutex;
    std::string mostRecentProcessName;

    std::atomic<bool> generating(false);
    std::thread generatorThread;
    std::uint64_t nextProcessNumber = 1;
    bool initialized = false;
    bool running = true;

    printMainMenu();

    std::string command;

    while (running) {
        if (!readCommand(command, "\nCSOPESY> ")) {
            break;
        }

        std::istringstream input(command);
        std::string action;
        input >> action;

        if (action == "scheduler") {
            std::string schedulerOption;
            input >> schedulerOption;
            if (schedulerOption == "-start") action = "scheduler-start";
            else if (schedulerOption == "-stop") action = "scheduler-stop";
            else if (schedulerOption == "-test") action = "scheduler-test";
        }
        else if (action == "scheduler_start") {
            action = "scheduler-start";
        }
        else if (action == "scheduler_stop") {
            action = "scheduler-stop";
        }

        if (action.empty()) {
            continue;
        }

        if (action == "exit") {
            running = false;
            continue;
        }

        if (action == "initialize") {
            if (initialized) {
                std::cout << "System is already initialized.\n";
                continue;
            }

            if (!config.loadConfig("config.txt")) {
                std::cout
                    << "Could not initialize. Check config.txt "
                    << "and the program's working directory.\n";
                continue;
            }

            scheduler = std::make_unique<Scheduler>(config);
            scheduler->start();
            initialized = true;
            std::cout << "System initialized successfully.\n";
            continue;
        }

        if (!initialized) {
            std::cout << "Please run initialize before using this command.\n";
            continue;
        }

        if (action == "help") {
            displayHelp();
        }
        else if (action == "clear") {
            clearConsole();
            printMainMenu();
        }
        else if (action == "screen") {
            std::string option;
            std::string name;
            input >> option >> name;

            if (option == "-s" || option == "-c") {
                if (name.empty()) {
                    std::cout << "Usage: screen " << option
                        << " <process_name> ";
                    if (option == "-s") {
                        std::cout << "<memory_size>\n";
                    }
                    else {
                        std::cout << "[memory_size] \"<instructions>\"\n";
                    }
                    continue;
                }

                std::uint64_t memorySize = 0;
                std::string commandTail;
                std::getline(input, commandTail);
                const std::size_t firstArgument = commandTail.find_first_not_of(" \t");
                if (firstArgument != std::string::npos) {
                    commandTail.erase(0, firstArgument);
                }

                std::string instructionText;
                bool inferMemory = false;
                std::vector<Instruction> processInstructions;

                if (option == "-c") {
                    if (commandTail.empty()) {
                        std::cout << "Usage: screen -c <process_name> "
                            << "[memory_size] \"<instructions>\"\n";
                        continue;
                    }

                    if (commandTail.front() == '"') {
                        inferMemory = true;
                        instructionText = commandTail;
                    }
                    else {
                        std::istringstream tailInput(commandTail);
                        std::string memoryText;
                        if (!(tailInput >> memoryText)) {
                            std::cout << "Usage: screen -c <process_name> "
                                << "[memory_size] \"<instructions>\"\n";
                            continue;
                        }

                        try {
                            std::size_t used = 0;
                            memorySize = std::stoull(memoryText, &used);
                            if (used != memoryText.size()) memorySize = 0;
                        }
                        catch (...) {
                            memorySize = 0;
                        }

                        std::getline(tailInput, instructionText);
                        const std::size_t instructionStart =
                            instructionText.find_first_not_of(" \t");
                        if (instructionStart != std::string::npos) {
                            instructionText.erase(0, instructionStart);
                        }
                    }

                    const std::size_t firstInstructionChar =
                        instructionText.find_first_not_of(" \t\r\n");
                    if (firstInstructionChar == std::string::npos) {
                        instructionText.clear();
                    }
                    else {
                        const std::size_t lastInstructionChar =
                            instructionText.find_last_not_of(" \t\r\n");
                        instructionText = instructionText.substr(
                            firstInstructionChar,
                            lastInstructionChar - firstInstructionChar + 1
                        );
                    }

                    if (!inferMemory
                        && (memorySize < 64 || memorySize > 65536
                            || (memorySize & (memorySize - 1)) != 0)) {
                        std::cout
                            << "Invalid memory allocation. Use a power of 2 "
                            << "from 64 to 65536 bytes.\n";
                        continue;
                    }

                    if (instructionText.size() < 2
                        || instructionText.front() != '"'
                        || instructionText.back() != '"') {
                        std::cout
                            << "Invalid command: instructions must be enclosed in "
                            << "double quotes.\n";
                        continue;
                    }
                    instructionText = instructionText.substr(
                        1, instructionText.size() - 2
                    );
                    std::size_t escapedQuote = 0;
                    while ((escapedQuote = instructionText.find("\\\"", escapedQuote))
                        != std::string::npos) {
                        instructionText.replace(escapedQuote, 2, "\"");
                        ++escapedQuote;
                    }

                    bool validInstructions = false;
                    processInstructions = parseCustomInstructions(
                        instructionText, validInstructions
                    );

                    if (!validInstructions) {
                        std::cout
                            << "Invalid command: provide 1 to 50 supported "
                            << "semicolon-separated instructions.\n";
                        continue;
                    }

                    if (inferMemory) {
                        memorySize = inferMemorySize(processInstructions);
                    }
                }
                else {
                    std::istringstream tailInput(commandTail);
                    std::string memoryText;
                    std::string extra;
                    if (!(tailInput >> memoryText) || (tailInput >> extra)) {
                        std::cout << "Usage: screen -s <process_name> "
                            << "<memory_size>\n";
                        continue;
                    }

                    try {
                        std::size_t used = 0;
                        memorySize = std::stoull(memoryText, &used);
                        if (used != memoryText.size()) memorySize = 0;
                    }
                    catch (...) {
                        memorySize = 0;
                    }

                    if (memorySize < 64 || memorySize > 65536
                        || (memorySize & (memorySize - 1)) != 0) {
                        std::cout
                            << "Invalid memory allocation. Use a power of 2 "
                            << "from 64 to 65536 bytes.\n";
                        continue;
                    }

                    processInstructions =
                        generateInstructions(name, config, memorySize);
                }

                if (memorySize < 64 || memorySize > 65536
                    || (memorySize & (memorySize - 1)) != 0) {
                    std::cout
                        << "Invalid memory allocation. Use a power of 2 "
                        << "from 64 to 65536 bytes.\n";
                    continue;
                }

                std::shared_ptr<Process> process;

                {
                    std::lock_guard<std::mutex> lock(screensMutex);

                    if (screens.find(name) != screens.end()) {
                        std::cout
                            << "A process with that name already exists.\n";
                        continue;
                    }

                    process = std::make_shared<Process>(
                        name, processInstructions, memorySize,
                        option == "-c"
                    );
                    screens.emplace(name, process);
                    if (option == "-c") {
                        customProcessNames.insert(name);
                    }
                    mostRecentProcessName = name;
                }

                scheduler->addProcess(process);
                openProcessScreen(process);
                clearConsole();
                printMainMenu();
            }
            else if (option == "-r") {
                std::string extra;
                if (input >> extra) {
                    std::cout << "Usage: screen -r <process_name>\n";
                    continue;
                }

                const bool useMostRecent = name.empty();
                if (useMostRecent) {
                    std::lock_guard<std::mutex> lock(screensMutex);
                    name = mostRecentProcessName;
                }

                if (name.empty()) {
                    std::cout << "Usage: screen -r <process_name>\n";
                    continue;
                }

                std::shared_ptr<Process> process;
                bool isCustomProcess = false;

                {
                    std::lock_guard<std::mutex> lock(screensMutex);
                    const auto found = screens.find(name);

                    if (found != screens.end()) {
                        process = found->second;
                    }
                    isCustomProcess =
                        customProcessNames.find(name) != customProcessNames.end();
                }

                if (process && process->hasMemoryAccessViolation()) {
                    std::ostringstream address;
                    address << "0x" << std::hex
                        << process->getInvalidAddress();

                    std::cout << "Process " << name
                        << " shut down due to memory access violation error "
                        << "that occurred at "
                        << process->getMemoryAccessViolationTime()
                        << ". " << address.str() << " invalid.\n";
                    continue;
                }

                if (!process
                    || (process->isFinished()
                        && !useMostRecent
                        && !isCustomProcess)) {
                    std::cout << "Process " << name << " not found.\n";
                    continue;
                }

                openProcessScreen(process);
                clearConsole();
                printMainMenu();
            }
            else if (option == "-ls") {
                std::vector<std::shared_ptr<Process>> processList =
                    scheduler->getProcesses();

                sortProcesses(processList);
                std::cout << buildUtilizationReport(
                    processList, *scheduler
                );
            }
            else {
                std::cout
                    << "Usage: screen -s <name> <bytes>, "
                    << "screen -c <name> [bytes] \"<instructions>\", "
                    << "screen -r [<name>], or screen -ls\n";
            }
        }
        else if (action == "scheduler-start" || action == "scheduler-test") {
            if (generating.exchange(true)) {
                std::cout
                    << "Process generation is already running.\n";
                continue;
            }

            if (generatorThread.joinable()) {
                generatorThread.join();
            }

            generatorThread = std::thread([&]() {
                std::mt19937_64 memoryGenerator(std::random_device{}());
                std::vector<std::uint64_t> processMemoryOptions;
                for (std::uint64_t size = config.minMemPerProc;
                    size <= config.maxMemPerProc;) {
                    processMemoryOptions.push_back(size);
                    if (size > config.maxMemPerProc / 2) break;
                    size *= 2;
                }
                std::uniform_int_distribution<std::size_t> memoryChoice(
                    0, processMemoryOptions.size() - 1);
                std::uint64_t nextTick =
                    scheduler->getCpuTicks() + config.batchProcessFreq;

                while (scheduler->waitForCpuTicks(nextTick, generating)) {
                    if (!generating) {
                        break;
                    }

                    const std::uint64_t processNumber = nextProcessNumber++;
                    std::ostringstream processName;

                    processName << 'p' << std::setw(2)
                        << std::setfill('0') << processNumber;

                    std::string name = processName.str();
                    const std::uint64_t memorySize =
                        processMemoryOptions[memoryChoice(memoryGenerator)];

                    auto process = std::make_shared<Process>(
                        name, generateInstructions(name, config, memorySize),
                        memorySize
                    );

                    if (!generating) {
                        break;
                    }

                    {
                        std::lock_guard<std::mutex> lock(screensMutex);

                        while (screens.find(name) != screens.end()) {
                            processName.str(std::string());
                            processName.clear();
                            processName << 'p' << std::setw(2)
                                << std::setfill('0') << nextProcessNumber++;
                            name = processName.str();

                            process = std::make_shared<Process>(
                                name,
                                generateInstructions(name, config, memorySize),
                                memorySize
                            );
                        }

                        screens.emplace(name, process);
                        mostRecentProcessName = name;
                    }

                    scheduler->addProcess(process);
                    nextTick += config.batchProcessFreq;
                }
                });

            std::cout << "Automatic process generation started.\n";
        }
        else if (action == "scheduler-stop") {
            if (!generating.exchange(false)) {
                std::cout
                    << "Automatic process generation is not running.\n";
                continue;
            }

            scheduler->notifyTickWaiters();

            if (generatorThread.joinable()) {
                generatorThread.join();
            }

            std::cout << "Automatic process generation stopped.\n";
        }
        else if (action == "process-smi") {
            printProcessSmi(*scheduler);
        }
        else if (action == "cpu-util") {
            std::cout << "CPU utilization by core\n";
            std::cout << std::left << std::setw(12) << "Core"
                << std::setw(16) << "Utilization" << "Ready queue\n";
            for (std::uint32_t core = 0; core < config.numCpu; ++core) {
                std::cout << std::left << std::setw(12) << ("CPU " + std::to_string(core + 1))
                    << std::setw(16) << (scheduler->isCoreBusy(core) ? "100%" : "0%")
                    << scheduler->getReadyQueueSize() << '\n';
            }
        }
        else if (action == "vmstat") {
            printVmstat(*scheduler);
        }
        else if (action == "report-util") {
            std::vector<std::shared_ptr<Process>> processList =
                scheduler->getProcesses();

            sortProcesses(processList);

            const std::string report =
                buildUtilizationReport(processList, *scheduler);

            const std::filesystem::path reportPath =
                std::filesystem::current_path() / "csopesy-log.txt";

            std::cout << "Report output path: "
                << reportPath.string() << '\n';

            bool reportSaved = false;
            std::filesystem::path savedPath = reportPath;
            DWORD projectWriteError = ERROR_SUCCESS;

#ifdef _WIN32
            HANDLE reportFile = CreateFileW(
                reportPath.c_str(),
                GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr
            );

            if (reportFile != INVALID_HANDLE_VALUE) {
                const std::string reportText = report;
                DWORD bytesWritten = 0;
                const DWORD bytesToWrite =
                    static_cast<DWORD>(reportText.size());

                const BOOL writeSucceeded = WriteFile(
                    reportFile,
                    reportText.data(),
                    bytesToWrite,
                    &bytesWritten,
                    nullptr
                );

                if (writeSucceeded == 0 || bytesWritten != bytesToWrite) {
                    projectWriteError = GetLastError();
                }
                else if (FlushFileBuffers(reportFile) == 0) {
                    projectWriteError = GetLastError();
                }
                else {
                    reportSaved = true;
                }

                CloseHandle(reportFile);
            }
            else {
                projectWriteError = GetLastError();
            }
#else
            {
                std::ofstream output(
                    reportPath,
                    std::ios::out | std::ios::trunc
                );

                if (output.is_open()) {
                    output << report;
                    output.flush();
                    reportSaved = static_cast<bool>(output);
                }
            }
#endif

            if (!reportSaved) {
#ifdef _WIN32
                if (projectWriteError != ERROR_SUCCESS) {
                    LPWSTR errorMessage = nullptr;
                    const DWORD messageLength = FormatMessageW(
                        FORMAT_MESSAGE_ALLOCATE_BUFFER |
                        FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS,
                        nullptr,
                        projectWriteError,
                        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                        reinterpret_cast<LPWSTR>(&errorMessage),
                        0,
                        nullptr
                    );

                    std::wcout << L"Could not save in the project folder. "
                        << L"Windows error " << projectWriteError;

                    if (messageLength > 0 && errorMessage != nullptr) {
                        std::wcout << L": " << errorMessage;
                        LocalFree(errorMessage);
                    }
                    else {
                        std::wcout << L".\n";
                    }
                }
                else {
                    std::cout
                        << "Could not save in the project folder. "
                        << "The file write did not complete.\n";
                }
#endif

                // Preserve a working report even when the project-folder
                // file cannot be opened.
                const std::filesystem::path fallbackPath =
                    std::filesystem::temp_directory_path() /
                    "csopesy-log.txt";

#ifdef _WIN32
                HANDLE fallbackFile = CreateFileW(
                    fallbackPath.c_str(),
                    GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr
                );

                if (fallbackFile != INVALID_HANDLE_VALUE) {
                    const std::string reportText = report;
                    DWORD bytesWritten = 0;
                    const DWORD bytesToWrite =
                        static_cast<DWORD>(reportText.size());

                    const BOOL writeSucceeded = WriteFile(
                        fallbackFile,
                        reportText.data(),
                        bytesToWrite,
                        &bytesWritten,
                        nullptr
                    );

                    const BOOL flushSucceeded = FlushFileBuffers(fallbackFile);
                    reportSaved = writeSucceeded != 0 &&
                        bytesWritten == bytesToWrite &&
                        flushSucceeded != 0;

                    CloseHandle(fallbackFile);

                    if (reportSaved) {
                        savedPath = fallbackPath;
                    }
                }
#else
                {
                    std::ofstream output(
                        fallbackPath,
                        std::ios::out | std::ios::trunc
                    );

                    if (output.is_open()) {
                        output << report;
                        output.flush();
                        reportSaved = static_cast<bool>(output);

                        if (reportSaved) {
                            savedPath = fallbackPath;
                        }
                    }
                }
#endif
            }

            if (!reportSaved) {
                std::cout
                    << "Could not save csopesy-log.txt in the project "
                    << "folder or the temporary directory.\n";
                continue;
            }

            std::cout << report;
            std::cout << "Saved report to: "
                << savedPath.string() << '\n';
        }
        else {
            std::cout << "Unknown command: " << action << '\n';
        }
    }

    if (generating.exchange(false)) {
        scheduler->notifyTickWaiters();
    }

    if (generatorThread.joinable()) {
        generatorThread.join();
    }

    if (scheduler) {
        scheduler->stop();
    }

    std::cout << "Exiting CSOPESY CLI.\n";
    return 0;
}
