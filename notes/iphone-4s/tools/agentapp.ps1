# A throwaway test app (appx, on the repository's resources) whose worker takes any guest agent request (agent-ops.h):
#   {"cmd":"agent","op":"get","arg":"/path"}   {"cmd":"agent","op":"put","arg":"/path 755","from":"C:/file"}
# It also builds crashcat, which crash.ps1 runs in iOS. worker.cpp is restored whatever happens.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $u = "$p\EXTERNAL\msys64\ucrt64\bin"
$w = "$p\src\worker.cpp"; $text = [IO.File]::ReadAllText($w); $at = '            } else if (cmd == "ui.dump") {'
if (($text -split [regex]::Escape($at)).Count -ne 2) { throw "worker.cpp changed: put the agent command in by hand" }
$code = '            } else if (cmd == "agent") {
                std::string body;
                if (command.contains("from")) {
                    std::ifstream in(fs::path(Widen(command.at("from").get<std::string>())), std::ios::binary);
                    body.assign(std::istreambuf_iterator<char>(in), {});
                }
                AgentReply reply = Agent(command.value("op", ""), command.value("arg", ""), body, 60s);
                result = {{"status", reply.status}, {"output", reply.body}};
'
try {
    [IO.File]::WriteAllText($w, "#include <fstream>`n" + $text.Replace($at, $code + $at)); & "$PSScriptRoot\app.ps1"
    New-Item -ItemType Directory -Force "$s\appx" | Out-Null; Copy-Item "$p\build\Test\iOS-Emulator.exe" "$s\appx\" -Force
} finally { [IO.File]::WriteAllText($w, $text) }
if (-not (Test-Path "$s\appx\resources")) { New-Item -ItemType Junction -Path "$s\appx\resources" -Target "$p\resources" | Out-Null }
$old = $env:Path; $env:Path = "$u;$env:Path"; & "$u\python.exe" "$PSScriptRoot\mkcat.py" "$s\appx"; $env:Path = $old
"build\Test holds the throwaway app now: run app.ps1 before mkapp.ps1"
