"""Registro oculto que carrega o script da ponte Lua; a UI agora é o app Trilha."""
from pathlib import Path

base = Path(__file__).resolve().parent
saida = base / "interfaces/autogather.xml"
saida.parent.mkdir(exist_ok=True)
# 1x1, sem recursos: não aparece na tela, mas o AUILuaDialog ainda criado.
texto = '<DIALOG Name="Win_AutoGather" Width="1" Height="1" CanEscClose="false"></DIALOG>'
saida.write_text(texto, encoding="utf-16")
