# 生成 LCD/lcd_font_cn.c —— 界面用到的 16x16 汉字点阵
#
# 做法：读 APP/app_ui.c，找出所有字符串里的汉字，用系统自带的宋体
# （SimSun）16px 点阵逐个取模，输出成 C 数组。格式和主板 OLED 的
# oled_font.c 相同：每行 2 字节（高位在左），共 16 行。
#
# 用法（在工程目录下执行）：
#   powershell -ExecutionPolicy Bypass -File tools\gen_font_cn.ps1
# 界面加了新字后重新运行一次即可。

param(
    [string]$Src  = (Join-Path $PSScriptRoot "..\APP\app_ui.c"),
    [string]$Out  = (Join-Path $PSScriptRoot "..\LCD\lcd_font_cn.c"),
    [string]$Font = "SimSun"
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class GdiFont {
  [DllImport("gdi32.dll", CharSet=CharSet.Unicode)] static extern IntPtr CreateFontW(int h,int w,int e,int o,int weight,int i,int u,int s,int cs,int op,int cp,int q,int pf,string face);
  [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr hdc, IntPtr h);
  [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr h);
  [DllImport("gdi32.dll", CharSet=CharSet.Unicode)] static extern bool TextOutW(IntPtr hdc,int x,int y,string s,int n);
  [DllImport("gdi32.dll")] static extern int SetBkMode(IntPtr hdc,int m);
  [DllImport("gdi32.dll")] static extern int SetTextColor(IntPtr hdc,int c);
  // 质量参数用 NONANTIALIASED_QUALITY(3)：不做平滑，宋体在这个字号取的是内置点阵
  public static IntPtr MakeFont(int size, string face) {
    return CreateFontW(-size, 0, 0, 0, 400, 0, 0, 0, 134, 0, 0, 3, 1, face); }
  public static void Draw(IntPtr hdc, IntPtr f, int x, int y, string s) {
    IntPtr old = SelectObject(hdc, f); SetBkMode(hdc, 1); SetTextColor(hdc, 0x000000);
    TextOutW(hdc, x, y, s, s.Length); SelectObject(hdc, old); }
  public static void Kill(IntPtr f) { DeleteObject(f); }
}
"@

$size = 16
$text = [System.IO.File]::ReadAllText($Src, [System.Text.Encoding]::UTF8)

# 去掉注释只留代码，再取出所有字符串字面量
$code = [regex]::Replace($text, '/\*.*?\*/', ' ', [System.Text.RegularExpressions.RegexOptions]::Singleline)
$code = [regex]::Replace($code, '//[^\r\n]*', ' ')
$lit  = [regex]::Matches($code, '"(?:[^"\\]|\\.)*"')

# 把一个字符串字面量的内容还原成真正的字符：
# 普通字符原样，"\xNN" 转义还原成一个字节，最后整体按 UTF-8 解码
function ConvertFrom-Literal([string]$body) {
    $bytes = New-Object 'System.Collections.Generic.List[byte]'
    for ($i = 0; $i -lt $body.Length; $i++) {
        if (($body[$i] -eq '\') -and ($i + 3 -lt $body.Length) -and ($body[$i + 1] -eq 'x')) {
            $bytes.Add([Convert]::ToByte($body.Substring($i + 2, 2), 16))
            $i += 3
        } elseif ($body[$i] -ne '\') {
            $bytes.AddRange([System.Text.Encoding]::UTF8.GetBytes([string]$body[$i]))
        }
    }
    return [System.Text.Encoding]::UTF8.GetString($bytes.ToArray())
}

$set = New-Object 'System.Collections.Generic.SortedSet[int]'
foreach ($m in $lit) {
    $s = ConvertFrom-Literal $m.Value.Substring(1, $m.Value.Length - 2)
    foreach ($ch in $s.ToCharArray()) {
        # 度符号（U+00B0）由 lcd_text.c 自己画，不收进字库
        if (([int]$ch -gt 0x7F) -and ([int]$ch -ne 0xB0)) { [void]$set.Add([int]$ch) }
    }
}
if ($set.Count -eq 0) { Write-Error "在 $Src 的字符串里没有找到汉字"; exit 1 }

$W   = $size + 8
$bmp = New-Object System.Drawing.Bitmap($W, $W, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
$g   = [System.Drawing.Graphics]::FromImage($bmp)
$g.Clear([System.Drawing.Color]::White)
$hfont = [GdiFont]::MakeFont($size, $Font)
if ($hfont -eq [IntPtr]::Zero) { Write-Error "找不到字体 $Font"; exit 1 }

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("/* 由 tools/gen_font_cn.ps1 自动生成，不要手改。")
[void]$sb.AppendLine(" * 界面（APP/app_ui.c 的字符串）用到的 $size x $size 汉字点阵，字体：$Font，共 $($set.Count) 个。")
[void]$sb.AppendLine(" * 每行 2 字节（高位在左），共 16 行；格式与主板 OLED 的 oled_font.c 相同。 */")
[void]$sb.AppendLine('#include "lcd_font_cn.h"')
[void]$sb.AppendLine("")
[void]$sb.AppendLine("const lcd_cn_glyph_t lcd_font_cn[] =")
[void]$sb.AppendLine("{")

foreach ($cp in $set) {
    $s = [string][char]$cp
    $g.Clear([System.Drawing.Color]::White)
    $hdc = $g.GetHdc()
    [GdiFont]::Draw($hdc, $hfont, 0, 0, $s)
    $g.ReleaseHdc($hdc)

    $bytes = @()
    for ($y = 0; $y -lt $size; $y++) {
        $b0 = 0
        $b1 = 0
        for ($x = 0; $x -lt 8; $x++)  { if ($bmp.GetPixel($x, $y).R -lt 128) { $b0 = $b0 -bor (0x80 -shr $x) } }
        for ($x = 8; $x -lt 16; $x++) { if ($bmp.GetPixel($x, $y).R -lt 128) { $b1 = $b1 -bor (0x80 -shr ($x - 8)) } }
        $bytes += ("0x{0:X2},0x{1:X2}" -f $b0, $b1)
    }
    [void]$sb.AppendLine("    {0x" + $cp.ToString("X4") + ", {" + ($bytes -join ",") + "}},  /* " + $s + " */")
}

[void]$sb.AppendLine("};")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("const uint16_t lcd_font_cn_num = " + $set.Count + ";")
[void]$sb.AppendLine()

[GdiFont]::Kill($hfont)
$g.Dispose()
$bmp.Dispose()

[System.IO.File]::WriteAllText($Out, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Write-Output ("已生成 " + $set.Count + " 个汉字点阵 -> " + $Out)
