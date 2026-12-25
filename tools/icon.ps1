param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

# Use a 16-unit grid so the smallest notification icon has a full pixel between bars.
function Write-ReceiverIcon([string]$Path, [Drawing.Color]$Ink, [switch]$App) {
    $file = [IO.BinaryWriter]::new([IO.File]::Create($Path))
    try {
        $sizes = 16,20,24,28,32,36,40,48,64
        if ($App) { $sizes += 128,256 }
        $file.Write([uint16]0)
        $file.Write([uint16]1)
        $file.Write([uint16]$sizes.Count)
        $offset = 6 + 16 * $sizes.Count
        $images = foreach ($size in $sizes) {
            $bitmap = [Drawing.Bitmap]::new($size,$size)
            $graphics = [Drawing.Graphics]::FromImage($bitmap)
            $graphics.SmoothingMode = 'AntiAlias'
            $graphics.PixelOffsetMode = 'Half'
            $graphics.ScaleTransform($size/16,$size/16)
            if ($App) {
                $tile = [Drawing.Drawing2D.GraphicsPath]::new()
                $tile.AddArc(0,0,7,7,180,90)
                $tile.AddArc(9,0,7,7,270,90)
                $tile.AddArc(9,9,7,7,0,90)
                $tile.AddArc(0,9,7,7,90,90)
                $tile.CloseFigure()
                $fill = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(20,99,205))
                $graphics.FillPath($fill,$tile)
                $tile.Dispose()
                $fill.Dispose()
                $graphics.TranslateTransform(2,2)
                $graphics.ScaleTransform(0.75,0.75)
            }
            $pen = [Drawing.Pen]::new($Ink,1.75)
            $pen.LineJoin = 'Round'
            $pen.StartCap = $pen.EndCap = 'Round'
            $graphics.DrawLine($pen,2,5,2,7)
            $graphics.DrawLine($pen,5,3,5,9)
            $graphics.DrawLine($pen,8,1,8,11)
            $graphics.DrawLine($pen,11,3,11,9)
            $graphics.DrawLine($pen,14,5,14,7)
            $tray = [Drawing.Drawing2D.GraphicsPath]::new()
            $tray.AddLine(2,11,2,12)
            $tray.AddArc(2,10,4,4,180,-90)
            $tray.AddLine(4,14,12,14)
            $tray.AddArc(10,10,4,4,90,-90)
            $tray.AddLine(14,12,14,11)
            $graphics.DrawPath($pen,$tray)
            $tray.Dispose()
            $png = [IO.MemoryStream]::new()
            $bitmap.Save($png,[Drawing.Imaging.ImageFormat]::Png)
            $file.Write([byte]($size % 256))
            $file.Write([byte]($size % 256))
            $file.Write([uint16]0)
            $file.Write([uint16]1)
            $file.Write([uint16]32)
            $file.Write([uint32]$png.Length)
            $file.Write([uint32]$offset)
            $offset += $png.Length
            ,$png.ToArray()
            $png.Dispose()
            $pen.Dispose()
            $graphics.Dispose()
            $bitmap.Dispose()
        }
        foreach ($image in $images) { $file.Write($image) }
    } finally {
        $file.Dispose()
    }
}

Write-ReceiverIcon "$Directory\receiver.ico" ([Drawing.Color]::White) -App
Write-ReceiverIcon "$Directory\tray-black.ico" ([Drawing.Color]::FromArgb(28,28,28))
Write-ReceiverIcon "$Directory\tray-white.ico" ([Drawing.Color]::White)
