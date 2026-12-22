#!/bin/zsh
# THROWAWAY SPIKE. usage: lo.sh file.docx outdir format  (capped: 25 s, 50 MB per file)
mkdir -p $2; ulimit -f 102400
perl -e 'alarm 25; exec @ARGV' /Applications/LibreOffice.app/Contents/MacOS/soffice -env:UserInstallation=file://$2/profile --headless --convert-to "$3" --outdir $2 $1 >$2/log 2>&1
echo "$1 -> $3: exit $?, $(ls $2 | grep -vE 'profile|log' | tr '\n' ' ')"
