# Session markers in EC.log

`EC.log` is truncated at every Client start.

- Login screen ready: `TC144 login video: intro ended`
- Login accepted: `DoOvertimeCheck(bStart=false, iCheckID=0`
- In world: `DoOvertimeCheck(bStart=false, iCheckID=1` or `SetServerTime`
- Link errors: `OutputLinkSevError`, `Wrong Data Version`
- Disconnect: `CECGameSession::OnLinkBroken(%s)`, `CECGameSession::IOCallBack, EVENT_DISCONNECT`
  (strings present in the binary; the dialog shown is `MsgBox_LinkBroken`, "Conexao com o
  servidor encerrada. Tentar novamente?").

Scheduled restarts are announced in chat (`System: Aviso: o servidor sera reiniciado ...`); the
Client keeps walking locally after the link drops, so position changes are not a liveness signal.

Native autologin: `ELEMENTCLIENT.EXE startbypatcher user:LOGIN pwd:PASS area:"GROUP" role:"NICK"`
fills login and character but leaves the server list open; one click on "Escolher" is needed
(911x1023 window: 379,716).
