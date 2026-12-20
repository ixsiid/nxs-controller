# Environment
Xiao nRF52840

$port = New-Object System.IO.Ports.SerialPort COM15,115200,None,8,one
$port.Open()
while ($true) {
    $line = $port.ReadLine()
    Write-Host $line
}