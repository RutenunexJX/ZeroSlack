# Windows integration test. Run with PowerShell 7 on a test desktop.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Evidence)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.Windows.Forms,UIAutomationClient,UIAutomationTypes,WindowsBase
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class NodeWindows {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int left, top, right, bottom; }
    public delegate bool Visit(IntPtr h, IntPtr data);
    [DllImport("user32")] public static extern IntPtr GetParent(IntPtr h);
    [DllImport("user32")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32")] public static extern bool GetClientRect(IntPtr h, out Rect r);
    [DllImport("user32")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32",EntryPoint="GetWindowLongPtrW")] public static extern IntPtr Style(IntPtr h, int index);
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("kernel32")] public static extern bool GetNamedPipeClientProcessId(IntPtr handle, out uint pid);
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern bool PostMessage(IntPtr h, int message, IntPtr w, IntPtr l);
    [DllImport("user32")] static extern uint MapVirtualKey(uint key, uint map);
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h,StringBuilder text,int size);
    [DllImport("user32")] static extern bool EnumWindows(Visit callback,IntPtr data);
    [DllImport("version",CharSet=CharSet.Unicode)] static extern uint GetFileVersionInfoSize(string path,out uint ignored);
    [DllImport("version",CharSet=CharSet.Unicode)] static extern bool GetFileVersionInfo(string path,uint zero,uint size,byte[] data);
    [DllImport("version",CharSet=CharSet.Unicode)] static extern bool VerQueryValue(IntPtr data,string path,out IntPtr text,out uint size);
    public static uint Pid(IntPtr h) { uint p; GetWindowThreadProcessId(h,out p); return p; }
    public static string[] Windows(uint pid) {
        var rows=new List<string>();
        EnumWindows((h,unused)=>{ if(Pid(h)!=pid) return true;
            var s=new StringBuilder(300); GetWindowText(h,s,300);
            rows.Add(h+" parent="+GetParent(h)+" visible="+IsWindowVisible(h)+" "+s);
            return true; },IntPtr.Zero);
        return rows.ToArray();
    }
    public static IntPtr Find(uint pid,string title) {
        IntPtr found=IntPtr.Zero;
        EnumWindows((h,unused)=>{ if (Pid(h)!=pid || !IsWindowVisible(h)) return true;
            var s=new StringBuilder(512); GetWindowText(h,s,512);
            if (s.ToString().IndexOf(title,StringComparison.OrdinalIgnoreCase)<0) return true;
            found=h; return false; },IntPtr.Zero);
        return found;
    }
    public static void Key(IntPtr h,int key) {
        int scan=(int)MapVirtualKey((uint)key,0)<<16;
        if (!PostMessage(h,0x100,(IntPtr)key,(IntPtr)(scan|1)) ||
            !PostMessage(h,0x101,(IntPtr)key,(IntPtr)(scan|unchecked((int)0xc0000001)))) throw new Exception("Cannot send test key");
    }
    public static void Close(IntPtr h) { PostMessage(h,0x10,IntPtr.Zero,IntPtr.Zero); }
    public static void Click(IntPtr h,int x,int y) {
        var at=(IntPtr)((y<<16)|(x&0xffff));
        foreach(int msg in new[]{0x200,0x201,0x202})
            if(!PostMessage(h,msg,(IntPtr)(msg==0x201 ? 1 : 0),at)) throw new Exception("Cannot select Design row");
    }
    public static string Contract(string path) {
        uint skip; uint size=GetFileVersionInfoSize(path,out skip); var data=new byte[size];
        if (size==0 || !GetFileVersionInfo(path,0,size,data)) return "";
        var pinned=GCHandle.Alloc(data,GCHandleType.Pinned);
        try { IntPtr text; uint length;
            return VerQueryValue(pinned.AddrOfPinnedObject(),@"\StringFileInfo\040904b0\DeskGridSession",out text,out length)
                ? Marshal.PtrToStringUni(text) : ""; } finally { pinned.Free(); }
    }
}
'@

$exePath = (Get-Item -LiteralPath $Exe).FullName
$cliPath = Join-Path (Split-Path $exePath) 'zeroslack-cli.exe'
$run = [IO.Path]::GetFullPath($Evidence)
if (Test-Path -LiteralPath $run) { throw "Evidence directory already exists: $run" }
[IO.Directory]::CreateDirectory($run) | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
$events = Join-Path $run 'events.jsonl'
$launched = [Collections.Generic.List[Diagnostics.Process]]::new()
$connections = [Collections.Generic.List[object]]::new()
$report = [ordered]@{ executable=$exePath; sha256=(Get-FileHash -LiteralPath $exePath).Hash; checks=@(); passed=$false }
function Record($label) {
    $report.checks += $label
    [IO.File]::WriteAllText((Join-Path $run 'result.json'), ($report | ConvertTo-Json -Depth 8), $utf8)
    Write-Host $label
}
function Check($value, [string]$detail) { if (!$value) { throw $detail } }
function Wait-Until([scriptblock]$predicate, [string]$detail, [int]$ms=15000) {
    $watch=[Diagnostics.Stopwatch]::StartNew()
    do {
        [Windows.Forms.Application]::DoEvents()
        $value = & $predicate
        if ($value) { return $value }
        Start-Sleep -Milliseconds 12
    } while ($watch.ElapsedMilliseconds -lt $ms)
    throw "Timed out: $detail"
}
function New-Process([string]$program, [string[]]$arguments, [bool]$capture=$false) {
    $info=[Diagnostics.ProcessStartInfo]::new($program)
    $info.WorkingDirectory=Split-Path $program
    $info.UseShellExecute=$false
    $info.RedirectStandardOutput=$capture
    $info.RedirectStandardError=$capture
    if ($capture) { $info.StandardOutputEncoding=$utf8; $info.StandardErrorEncoding=$utf8; $info.CreateNoWindow=$true }
    foreach ($arg in $arguments) { $info.ArgumentList.Add($arg) }
    $process=[Diagnostics.Process]::Start($info)
    $launched.Add($process)
    return $process
}
function Invoke-NodeCli([string[]]$arguments,[string]$expectedError='') {
    $proc=New-Process $cliPath $arguments $true
    $out=$proc.StandardOutput.ReadToEndAsync()
    $err=$proc.StandardError.ReadToEndAsync()
    Wait-Until { $proc.HasExited } 'ZeroSlack CLI' | Out-Null
    $response=$out.GetAwaiter().GetResult()
    if ($expectedError) {
        $reply=$response | ConvertFrom-Json -AsHashtable
        Check ($proc.ExitCode -ne 0 -and $reply.error.code -ceq $expectedError) "Expected CLI error $expectedError, received $response"
        return
    }
    if ($proc.ExitCode -ne 0) { throw "CLI failed: $response $($err.GetAwaiter().GetResult())" }
    return ($response | ConvertFrom-Json -AsHashtable).data
}
function Session-Info($proc) {
    $sessions=(Invoke-NodeCli @('sessions','--profile',(Join-Path $run 'cli'))).sessions
    return $sessions | Where-Object { $_.processId -eq $proc.Id } | Select-Object -First 1
}
function Document($identity,$folder,$file,$action='inspect',$expected=$null,[string]$expectedError='') {
    $query=@{command="document.$action";workspace=$folder;file=$file}
    if ($expected) { $query.expectedRevision=$expected.revision; $query.expectedDiskRevision=$expected.diskRevision }
    $path=Join-Path $run 'request.json'
    [IO.File]::WriteAllText($path,($query | ConvertTo-Json -Compress),$utf8)
    return Invoke-NodeCli @('api',$path,'--session',$identity.sessionId,'--profile',(Join-Path $run 'cli')) $expectedError
}
function Log-Frame($node,$direction,$message) {
    $entry = @{ node=$node.name; pid=$node.process.Id; direction=$direction; frame=$message }
    [IO.File]::AppendAllText($events,($entry | ConvertTo-Json -Depth 6 -Compress) + [Environment]::NewLine,$utf8)
}
function Send($node,$message) {
    Log-Frame $node 'host' $message
    $node.writer.WriteLine(($message | ConvertTo-Json -Depth 6 -Compress))
}
function Receive($node,[string]$event) {
    do {
        $read=$node.reader.ReadLineAsync()
        Wait-Until { $read.IsCompleted } "$($node.name) / $event" | Out-Null
        $raw=$read.GetAwaiter().GetResult()
        if (!$raw) { throw "$($node.name) closed the channel while waiting for $event" }
        $msg=$raw | ConvertFrom-Json -AsHashtable
        Log-Frame $node 'app' $msg
        if ($msg.event -eq 'error' -and $event -ne 'error') { throw $msg.message }
    } until ($msg.event -eq $event)
    return $msg
}
function Open-Node($name,$folder,$location,$surface,[switch]$ExpectError,[int]$ParentProcess=$PID) {
    $endpoint="ZeroSlack-node-test-$([guid]::NewGuid().ToString('N'))"
    $pipe=[IO.Pipes.NamedPipeServerStream]::new($endpoint,[IO.Pipes.PipeDirection]::InOut,1,
        [IO.Pipes.PipeTransmissionMode]::Byte,[IO.Pipes.PipeOptions]::Asynchronous)
    $waiting=$pipe.WaitForConnectionAsync()
    $argv=@('--deskgrid-session',$endpoint,$folder)
    if ($null -ne $location) { $argv+=@('--deskgrid-locator',$(if ($location -is [string]) {$location} else {$location | ConvertTo-Json -Compress})) }
    $proc=New-Process $exePath $argv
    Wait-Until { if ($proc.HasExited) { throw "Guest startup failed (exit $($proc.ExitCode))" }; $waiting.IsCompleted } "$name pipe" | Out-Null
    $waiting.GetAwaiter().GetResult() | Out-Null
    $node=@{name=$name;process=$proc;pipe=$pipe;surface=$surface;child=[IntPtr]::Zero}
    $connections.Add($node)
    $node.reader=[IO.StreamReader]::new($pipe,$utf8,$false,4096,$true)
    $node.writer=[IO.StreamWriter]::new($pipe,$utf8,4096,$true)
    $node.writer.NewLine="`n"; $node.writer.AutoFlush=$true
    [uint32]$peer=0
    Check ([NodeWindows]::GetNamedPipeClientProcessId($pipe.SafePipeHandle.DangerousGetHandle(),[ref]$peer) -and $peer -eq $proc.Id) 'Unexpected pipe peer'
    $hello=Receive $node 'hello'
    Check ($hello.contract -ceq 'deskgrid.zeroslack/v1' -and $hello.pid -is [string] -and [int]$hello.pid -eq $proc.Id) 'Incorrect hello'
    Send $node @{op='attach';parent=$surface.Handle.ToInt64().ToString();parentPid=$ParentProcess.ToString()}
    if ($ExpectError) {
        $errorFrame=Receive $node 'error'
        Check (![string]::IsNullOrWhiteSpace($errorFrame.message)) 'Missing failure detail'
        Wait-Until { $proc.HasExited } "$name exit" | Out-Null
        Check ($proc.ExitCode -ne 0) 'Invalid node exited successfully'
        return $errorFrame.message
    }
    $ready=Receive $node 'ready'
    $node.child=[IntPtr]::new([int64]$ready.hwnd)
    Check ([NodeWindows]::Pid($node.child) -eq $proc.Id -and [NodeWindows]::GetParent($node.child) -eq $surface.Handle) 'Incorrect returned window'
    Check (([NodeWindows]::Style($node.child,-16).ToInt64() -band 0x40000000) -ne 0) 'Returned HWND is not a child'
    return $node
}
function Action($node,$op,$event) { Send $node @{op=$op}; return Receive $node $event }
function State($node) { return Action $node 'state' 'state' }
function Check-Location($state,$path,$row,$col) {
    Check ([IO.Path]::GetFullPath($state.file) -eq $path -and $state.line -eq $row -and $state.column -eq $col) "Incorrect source position: $($state | ConvertTo-Json -Compress)"
}
function Same-View($saved,$actual) {
    foreach ($field in 'workspace','file','line','column','scrollX','scrollY','dirty') {
        Check ($saved[$field] -ceq $actual[$field]) "Resume changed $field ($($saved[$field]) to $($actual[$field]))"
    }
}
function Save-View($node,[string]$name) {
    $oldDpi=[NodeWindows]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))
    $rect=[NodeWindows+Rect]::new()
    Check ([NodeWindows]::GetClientRect($node.child,[ref]$rect)) 'Missing native child bounds'
    $report[$name]=@{width=$rect.right;height=$rect.bottom;dpi=[NodeWindows]::GetDpiForWindow($node.child)}
    $bitmap=[Drawing.Bitmap]::new($rect.right,$rect.bottom)
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try {
        $dc=$graphics.GetHdc()
        try { Check ([NodeWindows]::PrintWindow($node.child,$dc,2)) 'Native capture failed' }
        finally { $graphics.ReleaseHdc($dc) }
        $bitmap.Save((Join-Path $run $name),[Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $graphics.Dispose(); $bitmap.Dispose()
        if ($oldDpi -ne [IntPtr]::Zero) { [void][NodeWindows]::SetThreadDpiAwarenessContext($oldDpi) }
    }
}
function Panel-Tab($child,[string]$label) {
    $root=[Windows.Automation.AutomationElement]::FromHandle($child)
    $condition=[Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::TabItem)
    $tabs=$root.FindAll([Windows.Automation.TreeScope]::Descendants,$condition)
    $tab=$tabs | Where-Object { $_.Current.Name -eq $label } | Select-Object -First 1
    Check $tab "Missing real tab $label. Available: $(($tabs | ForEach-Object {$_.Current.Name}) -join ', ')"
    $selection=$tab.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern)
    $selection.Select()
    Wait-Until { $selection.Current.IsSelected } "$label selection" | Out-Null
}
function Design-Definition($node,[string]$module,$file) {
    $root=[Windows.Automation.AutomationElement]::FromHandle($node.child)
    $desc=[Windows.Automation.TreeScope]::Descendants
    $all=[Windows.Automation.Condition]::TrueCondition
    $controls=$root.FindAll($desc,$all)
    $search=$controls | Where-Object { $_.Current.AutomationId -like '*navigationDesignSearchLineEdit' } | Select-Object -First 1
    Check $search 'Missing real Design search control'
    $search.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($module)
    $typeProperty=[Windows.Automation.AutomationElement]::ControlTypeProperty
    $rowTypes=[Windows.Automation.OrCondition]::new([Windows.Automation.Condition[]]@(
        [Windows.Automation.PropertyCondition]::new($typeProperty,[Windows.Automation.ControlType]::TreeItem),
        [Windows.Automation.PropertyCondition]::new($typeProperty,[Windows.Automation.ControlType]::DataItem),
        [Windows.Automation.PropertyCondition]::new($typeProperty,[Windows.Automation.ControlType]::ListItem)))
    $row=Wait-Until {
        # Qt replaces the accessible tree during asynchronous indexing.
        try {
            $root.FindAll($desc,$rowTypes) | Where-Object { $_.Current.Name -like "*$module*" } | Select-Object -First 1
        } catch [System.Management.Automation.MethodInvocationException] { return $null }
    } "indexed Design module $module"
    $report.designModule=$row.Current.Name
    Save-View $node 'hosted-b.png'
    $rect=$row.Current.BoundingRectangle
    $rootRect=$root.Current.BoundingRectangle
    $client=[NodeWindows+Rect]::new()
    [void][NodeWindows]::GetClientRect($node.child,[ref]$client)
    $x=[int](($rect.X+$rect.Width/2-$rootRect.X)*$client.right/$rootRect.Width)
    $y=[int](($rect.Y+$rect.Height/2-$rootRect.Y)*$client.bottom/$rootRect.Height)
    $report.designPoint=@{root=$rootRect.ToString();row=$rect.ToString();x=$x;y=$y}
    [NodeWindows]::Click($node.child,$x,$y)
    $selection=$row.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern)
    Wait-Until { $selection.Current.IsSelected } 'selecting the indexed module row' | Out-Null
    [NodeWindows]::Key($node.child,0x0d)
    $definition=Wait-Until { $v=State $node; if($v.Contains('line') -and $v.line -eq 1){$v} } "Design navigation to $module"
    Check ([IO.Path]::GetFullPath($definition.file) -eq $file) 'Design opened a different workspace source'
    Save-View $node 'design-definition.png'
}
function Pending-Dialog($proc) {
    return Wait-Until { $h=[NodeWindows]::Find($proc.Id,'Pending Documents'); if ($h -ne [IntPtr]::Zero) {$h} } 'Pending Documents dialog'
}
function Dialog-Button($proc,[string]$label) {
    $dialog=Pending-Dialog $proc
    $root=[Windows.Automation.AutomationElement]::FromHandle($dialog)
    $cond=[Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::NameProperty,$label)
    $button=$root.FindFirst([Windows.Automation.TreeScope]::Descendants,$cond)
    Check $button "Missing normal close decision $label"
    $button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
}
function Fixture($name,[int]$base) {
    $folder=Join-Path $run "$name 工程"
    $rtl=Join-Path $folder 'rtl'
    [IO.Directory]::CreateDirectory($rtl) | Out-Null
    $path=Join-Path $rtl 'node value.sv'
    $lines=@("module node_$name;") + @(1..230 | ForEach-Object { "    localparam int ${name}_$_ = $($base+$_);" }) + @('endmodule','')
    $text=$lines -join "`n"
    [IO.File]::WriteAllText($path,$text,$utf8)
    return @{folder=$folder;file=$path;text=$text}
}

[void][Windows.Forms.Application]::SetHighDpiMode([Windows.Forms.HighDpiMode]::PerMonitorV2)
[void][NodeWindows]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))
$form=[Windows.Forms.Form]::new()
$form.Text='ZeroSlack native protocol fixture'
$form.ClientSize=[Drawing.Size]::new(1050,680)
$aPanel=[Windows.Forms.Panel]::new(); $bPanel=[Windows.Forms.Panel]::new()
foreach ($panel in $aPanel,$bPanel) { $panel.Dock='Fill'; $form.Controls.Add($panel) }
try {
    Check ([NodeWindows]::Contract($exePath) -ceq 'deskgrid.zeroslack/v1') 'Missing VERSIONINFO compatibility marker'
    Record 'Executable contract verified with VerQueryValueW'
    $a=Fixture 'Alpha' 1100; $b=Fixture 'Beta' 8100; $stand=Fixture 'Standalone' 4100
    $oldFile=Join-Path $a.folder 'old-session.sv'
    [IO.File]::WriteAllText($oldFile,"module old_session; endmodule`n",$utf8)
    $legacy=Join-Path $a.folder '.zs'
    $oldLayout=@{schema='ZeroSlack.WorkspaceSessionState';version=1;tabs=@(@{path='old-session.sv';active=$true})} | ConvertTo-Json -Depth 4
    [IO.File]::WriteAllText($legacy,$oldLayout,$utf8)
    $plain=New-Process $exePath @('--isolated-profile',(Join-Path $run 'independent profile'),$stand.file)
    $plainId=Wait-Until { Session-Info $plain } 'independent GUI'
    $plainDoc=Wait-Until { $d=Document $plainId $stand.folder $stand.file; if($d.adopted){$d} } 'ordinary positional document'
    $form.Show(); $aPanel.BringToFront()
    $anchorA=@{file='rtl/node value.sv';line=66;column=12}
    $anchorB=@{file='rtl/node value.sv';line=144;column=22}
    $an=Open-Node 'A' $a.folder $anchorA $aPanel
    $av=Action $an 'activate' 'activated'
    Check-Location $av $a.file 66 12
    Check ([IO.Path]::GetFullPath($av.workspace) -eq $a.folder -and [NodeWindows]::IsWindowVisible($an.child)) 'A workspace or visibility mismatch'
    $aid=Session-Info $an.process
    $before=Document $aid $a.folder $a.file
    Check ($before.adopted -and $before.text -ceq $a.text) 'First source does not match A'
    Document $aid $a.folder $oldFile 'inspect' $null 'document_not_open'
    Save-View $an 'hosted-a.png'
    [NodeWindows]::Key($an.child,0x37)
    $dirty=Wait-Until { $d=Document $aid $a.folder $a.file; if($d.dirty){$d} } 'editing inside the native child'
    $lines=$a.text.Split("`n")
    $lines[65]=$lines[65].Insert(11,'7')
    $expected=$lines -join "`n"
    Check ($dirty.text -ceq $expected -and [IO.File]::ReadAllText($a.file) -ceq $a.text) 'The edit hit the wrong buffer or changed disk'
    [NodeWindows]::Key($an.child,0x22)
    $savedA=Wait-Until { $v=State $an; if($v.line -gt 66 -and $v.scrollY -ne $av.scrollY){$v} } 'moving cursor and scrolling A'
    $suspended=Action $an 'suspend' 'suspended'
    Same-View $savedA $suspended
    Check (![NodeWindows]::IsWindowVisible($an.child)) 'A remained visible'
    $bPanel.BringToFront()
    $bn=Open-Node 'B' $b.folder $anchorB $bPanel
    $bv=Action $bn 'activate' 'activated'
    Check-Location $bv $b.file 144 22
    $bid=Session-Info $bn.process
    Check (@($plainId.profile,$aid.profile,$bid.profile | Select-Object -Unique).Count -eq 3) 'Shared local profile'
    $bdoc=Document $bid $b.folder $b.file
    Check ($bdoc.text -ceq $b.text -and !$bdoc.dirty) 'B adopted A state'
    Record 'Two processes and native child HWNDs opened distinct Unicode workspaces at exact one-based positions'
    Panel-Tab $bn.child 'Design'
    Design-Definition $bn 'node_Beta' $b.file
    Panel-Tab $bn.child 'Problems'
    [void](Action $bn 'suspend' 'suspended')
    $aPanel.BringToFront()
    $resumed=Action $an 'activate' 'activated'
    Same-View $savedA $resumed
    Check ([NodeWindows]::GetParent($an.child) -eq $aPanel.Handle -and (Document $aid $a.folder $a.file).text -ceq $expected) 'A editor was replaced'
    $form.ClientSize=[Drawing.Size]::new(990,615)
    Send $an @{op='layout'}
    Wait-Until {
        $r=[NodeWindows+Rect]::new(); $p=[NodeWindows+Rect]::new()
        [void][NodeWindows]::GetClientRect($an.child,[ref]$r); [void][NodeWindows]::GetClientRect($aPanel.Handle,[ref]$p)
        $r.right -eq $p.right -and $r.bottom -eq $p.bottom
    } 'native child layout' | Out-Null
    Record 'Design and Problems tabs operated. A resumed the same window, file, caret, scroll and unsaved edit'
    $undo=Document $aid $a.folder $a.file 'undo' $dirty
    Check ($undo.text -ceq $a.text) 'Normal editor undo lost its history'
    $redo=Document $aid $a.folder $a.file 'redo' $undo
    Check ($redo.text -ceq $expected) 'Normal editor redo failed'
    $written=Document $aid $a.folder $a.file 'save' $redo
    Check (!$written.dirty -and [IO.File]::ReadAllText($a.file) -ceq $expected -and [IO.File]::ReadAllText($b.file) -ceq $b.text) 'Normal save wrote wrong data'
    Record 'Normal document undo, redo and save verified against distinct A/B disk contents'
    [NodeWindows]::Key($an.child,0x38)
    $edited=Wait-Until { $d=Document $aid $a.folder $a.file; if($d.dirty){$d} } 'second unsaved edit'
    Send $an @{op='close'}
    [void](Pending-Dialog $an.process)
    [void](Action $an 'suspend' 'suspended')
    Check ([NodeWindows]::Find($an.process.Id,'Pending Documents') -eq [IntPtr]::Zero) 'Suspension left the save dialog visible'
    $modal=Action $an 'activate' 'activated'
    Check ($modal.modal -eq 'Pending Documents') 'Resume lost the normal pending-save dialog'
    Dialog-Button $an.process 'Cancel'
    [void](Receive $an 'closeCanceled')
    Check ((Document $aid $a.folder $a.file).text -ceq $edited.text) 'Cancel discarded the edit'
    Send $an @{op='close'}
    [void](Pending-Dialog $an.process)
    [void](Action $an 'suspend' 'suspended')
    [void](Action $an 'release' 'released')
    Dialog-Button $an.process 'Cancel'
    Check ([NodeWindows]::GetParent($an.child) -eq [IntPtr]::Zero -and (Document $aid $a.folder $a.file).text -ceq $edited.text) 'Release discarded or stranded the editor'
    [NodeWindows]::Close($an.child)
    Dialog-Button $an.process 'Save All'
    Wait-Until { $an.process.HasExited } 'save and close detached A' | Out-Null
    Check ([IO.File]::ReadAllText($a.file) -ceq $edited.text) 'Detached close lost pending text'
    Check ([IO.File]::ReadAllText($legacy) -ceq $oldLayout) 'A legacy session was overwritten'
    Record 'Managed close cancellation and suspended release retained edits. Detached Save All wrote exact text'
    $bPanel.BringToFront()
    [void](Action $bn 'activate' 'activated')
    [void](Action $bn 'close' 'closed')
    Wait-Until { $bn.process.HasExited } 'normal managed close' | Out-Null
    [IO.File]::WriteAllText((Join-Path $a.folder 'archived.zblock'),'old block',$utf8)
    [IO.File]::WriteAllText((Join-Path $a.folder 'notes.md'),'# Notes',$utf8)
    $bad=@(
        @('missing-workspace',(Join-Path $run 'missing'),$null),
        @('missing-file',$a.folder,@{file='missing.sv';line=1;column=1}),
        @('retired-file',$a.folder,@{file='archived.zblock';line=1;column=1}),
        @('non-source',$a.folder,@{file='notes.md';line=1;column=1}),
        @('outside-file',$a.folder,@{file=$b.file;line=144;column=22}),
        @('stale-line',$b.folder,@{file=$b.file;line=900;column=1}),
        @('stale-column',$b.folder,@{file=$b.file;line=1;column=500}),
        @('invalid-json',$a.folder,'{bad'),
        @('zero-position',$a.folder,@{file=$a.file;line=0;column=1})
    )
    foreach ($case in $bad) { [void](Open-Node $case[0] $case[1] $case[2] $bPanel -ExpectError) }
    $locked=Join-Path $a.folder 'locked.sv'
    $stream=[IO.File]::Open($locked,[IO.FileMode]::Create,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    try { [void](Open-Node 'locked-file' $a.folder @{file='locked.sv';line=1;column=1} $bPanel -ExpectError) }
    finally { $stream.Dispose() }
    [void](Open-Node 'foreign-parent-pid' $a.folder $anchorA $bPanel -ExpectError -ParentProcess $plain.Id)
    $workspaceOnly=Open-Node 'workspace-only' $a.folder $null $aPanel
    $v=Action $workspaceOnly 'activate' 'activated'
    Check ([IO.Path]::GetFullPath($v.workspace) -eq $a.folder) 'Workspace-only target failed'
    [void](Action $workspaceOnly 'release' 'released')
    Wait-Until { $workspaceOnly.process.HasExited } 'clean release' | Out-Null
    $retry=Open-Node 'retry' $b.folder $anchorB $bPanel
    Check-Location (Action $retry 'activate' 'activated') $b.file 144 22
    $rid=Session-Info $retry.process
    [NodeWindows]::Key($retry.child,0x39)
    $pending=Wait-Until { $d=Document $rid $b.folder $b.file; if($d.dirty){$d} } 'retry edit'
    $bPanel.Dispose()
    $retry.pipe.Dispose()
    Dialog-Button $retry.process 'Cancel'
    Wait-Until { [NodeWindows]::Find($retry.process.Id,'Pending Documents') -eq [IntPtr]::Zero } 'canceling the disconnected close' | Out-Null
    $restored=Document $rid $b.folder $b.file
    $report.disconnection=@{windows=[NodeWindows]::Windows($retry.process.Id);sameText=($restored.text -ceq $pending.text);dirty=$restored.dirty}
    Check ($report.disconnection.sameText -and $restored.dirty) 'Destroyed host surface or broken connection lost the pending text'
    $recovered=Wait-Until {
        $h=[NodeWindows]::Find($retry.process.Id,'ZeroSlack')
        if($h -ne [IntPtr]::Zero -and [NodeWindows]::GetParent($h) -eq [IntPtr]::Zero){$h}
    } 'independent window after host loss'
    [NodeWindows]::Close($recovered); Dialog-Button $retry.process 'Save All'
    Wait-Until { $retry.process.HasExited } 'detached B exit' | Out-Null
    Check ([IO.File]::ReadAllText($b.file) -ceq $pending.text) 'Disconnected save lost data'
    $after=Document $plainId $stand.folder $stand.file
    Check ($plainDoc.revision -ceq $after.revision -and $after.text -ceq $stand.text -and !$after.dirty) 'Independent GUI changed'
    $normal=[NodeWindows]::Find($plain.Id,'ZeroSlack')
    Check ($normal -ne [IntPtr]::Zero) 'Ordinary GUI was not left standalone'
    [NodeWindows]::Close($normal)
    Wait-Until { $plain.HasExited } 'ordinary GUI close' | Out-Null
    [IO.File]::WriteAllBytes((Join-Path $a.folder 'binary.sv'),[byte[]](109,111,100,117,108,101,0,59))
    [void](Open-Node 'binary-file' $a.folder @{file='binary.sv';line=1;column=1} $aPanel -ExpectError)
    foreach($initial in @(@{file='rtl/node value.sv'},@{file=$a.file;line=13})) {
        $only=Open-Node 'default-position' $a.folder $initial $aPanel
        $expectedLine=if ($initial.ContainsKey('line')) {$initial.line} else {1}
        Check-Location (Action $only 'activate' 'activated') $a.file $expectedLine 1
        [void](Action $only 'release' 'released')
        Wait-Until { $only.process.HasExited } 'default-position release' | Out-Null
    }
    $report.passed=$true
    Record 'Invalid targets and attach rejected, retry and workspace-only launch passed, disconnect preserved edits and independent GUI remained intact'
} catch {
    $report.error=$_.Exception.Message
    $report.location=$_.InvocationInfo.PositionMessage
    [IO.File]::WriteAllText((Join-Path $run 'result.json'),($report | ConvertTo-Json -Depth 8),$utf8)
    throw
} finally {
    foreach ($connection in $connections) { $connection.pipe.Dispose() }
    foreach ($proc in $launched) { if (!$proc.HasExited) { $proc.Kill(); [void]$proc.WaitForExit(3000) }; $proc.Dispose() }
    $form.Dispose()
}
