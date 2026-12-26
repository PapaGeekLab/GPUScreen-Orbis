param([string]$Sortie)
Add-Type -AssemblyName System.Drawing
$W = 512
$bmp = New-Object System.Drawing.Bitmap $W, $W
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'
$g.Clear([System.Drawing.Color]::FromArgb(255, 18, 20, 38))
# meuble de la télé
$caisse = New-Object System.Drawing.Drawing2D.GraphicsPath
$r = 46; $x = 56; $y = 70; $w = 400; $h = 320
$caisse.AddArc($x, $y, $r, $r, 180, 90); $caisse.AddArc($x + $w - $r, $y, $r, $r, 270, 90)
$caisse.AddArc($x + $w - $r, $y + $h - $r, $r, $r, 0, 90); $caisse.AddArc($x, $y + $h - $r, $r, $r, 90, 90); $caisse.CloseFigure()
$g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 70, 74, 92))), $caisse)
# écran bombé
$ecran = New-Object System.Drawing.Drawing2D.GraphicsPath
$ex = 86; $ey = 98; $ew = 340; $eh = 262; $er = 60
$ecran.AddArc($ex, $ey, $er, $er, 180, 90); $ecran.AddArc($ex + $ew - $er, $ey, $er, $er, 270, 90)
$ecran.AddArc($ex + $ew - $er, $ey + $eh - $er, $er, $er, 0, 90); $ecran.AddArc($ex, $ey + $eh - $er, $er, $er, 90, 90); $ecran.CloseFigure()
$grad = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.Point 0, $ey), (New-Object System.Drawing.Point 0, ($ey + $eh)), ([System.Drawing.Color]::FromArgb(255, 60, 140, 230)), ([System.Drawing.Color]::FromArgb(255, 30, 60, 140))
$g.FillPath($grad, $ecran)
$g.SetClip($ecran)
# gros pixels : un petit personnage carré et un sol
$px = 22
$sol = [System.Drawing.Color]::FromArgb(255, 70, 190, 80)
for ($i = 0; $i -lt 16; $i++) { $g.FillRectangle((New-Object System.Drawing.SolidBrush $sol), $ex + $i * $px, $ey + $eh - 2 * $px, $px - 1, 2 * $px) }
$motif = @('..XX..', '.XXXX.', 'XX..XX', 'XXXXXX', '.X..X.')
$c = [System.Drawing.Color]::FromArgb(255, 250, 210, 60)
for ($l = 0; $l -lt $motif.Count; $l++) { for ($k = 0; $k -lt 6; $k++) { if ($motif[$l][$k] -eq 'X') {
    $g.FillRectangle((New-Object System.Drawing.SolidBrush $c), 190 + $k * $px, $ey + $eh - 2 * $px - (5 - $l) * $px, $px - 1, $px - 1) } } }
# lignes de télé
$ligne = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(90, 0, 0, 0))
for ($yy = $ey; $yy -lt $ey + $eh; $yy += 6) { $g.FillRectangle($ligne, $ex, $yy, $ew, 2) }
$g.ResetClip()
# reflet
$g.FillEllipse((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(40, 255, 255, 255))), $ex + 20, $ey + 12, 150, 60)
# texte
$f = New-Object System.Drawing.Font 'Segoe UI', 46, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
$fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = [System.Drawing.StringAlignment]::Center
function Centrer($t, $taille, $pinceau, $yHaut) {
    $ch = New-Object System.Drawing.Drawing2D.GraphicsPath
    $ch.AddString($t, (New-Object System.Drawing.FontFamily 'Segoe UI'), [int][System.Drawing.FontStyle]::Bold, [single]$taille, (New-Object System.Drawing.PointF 0, 0), [System.Drawing.StringFormat]::GenericTypographic)
    $b = $ch.GetBounds()
    $mx = New-Object System.Drawing.Drawing2D.Matrix
    $mx.Translate([single]((512 - $b.Width) / 2 - $b.X), [single]($yHaut - $b.Y))
    $ch.Transform($mx); $g.FillPath($pinceau, $ch) }
Centrer 'GPU SCREEN' 50 ([System.Drawing.Brushes]::White) 412
$f2 = New-Object System.Drawing.Font 'Segoe UI', 28, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
Centrer 'SNES - CRT' 30 (New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 250, 210, 60))) 470
$g.Dispose()
$bmp.Save($Sortie, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
