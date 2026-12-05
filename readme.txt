CSOPESY MO2 - Multitasking OS Emulator

Members

- Hernaez, Raeka Estrelle R.
- Liwanag, Ram Miguel C.
- Serrano, Paul Rhazzel
- Tamayo, Chelsea Nichole C.

Build and Run in Visual Studio

1. Open CSOPESY_MO2.slnx.
2. Select the x64 configuration and build the solution.
3. Run the console application from Visual Studio.
4. Keep config.txt in the program's working directory. At the prompt, type
   initialize before using emulator commands.

The program reads config.txt when initialize is run. It writes utilization
reports to csopesy-log.txt and simulated swapped pages to
csopesy-backing-store.txt in the program's working directory.

Main entry point: main.cpp (main())

Commands include initialize, help, clear, screen (-s, -c, -r, -ls),
scheduler-start / scheduler-test / scheduler-stop, process-smi, vmstat,
cpu-util, report-util, and exit.

Custom-process instructions supported by screen -c include PRINT, DECLARE,
ADD, SUB/SUBTRACT, READ, WRITE, SLEEP, FOR, SEMAPHORE, ACQUIRE, and RELEASE.
The custom process memory size may be omitted; in that form, the emulator
chooses the smallest valid allocation that contains its READ/WRITE addresses.
Use screen -r without a name to reopen the latest process screen and its logs.
FOR syntax: FOR <count> { instruction; instruction } or FOR([instruction; instruction], <count>)
Semaphore syntax: SEMAPHORE <name> <permits>, ACQUIRE <name> [permits],
and RELEASE <name> [permits].
