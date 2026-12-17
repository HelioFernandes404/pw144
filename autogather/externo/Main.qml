import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtCore

ApplicationWindow {
    id: root
    visible: true
    width: 732; height: 815
    minimumWidth: 460; minimumHeight: 600
    title: "Trilha • The Classic PW"
    Material.theme: Material.Dark
    Material.accent: bridge.accent
    color: "#0b1215"
    property var info: bridge.info
    property var path: JSON.parse(saved.route)
    property var redo: []

    component SoftButton: Rectangle {
        id: btn
        property string label: ""
        property bool primary: false
        property bool danger: false
        property color accent: "#ffd60a"
        signal clicked()
        implicitWidth: txt.implicitWidth + 26
        implicitHeight: 32
        radius: 9
        opacity: enabled ? 1 : 0.38
        color: primary ? (danger ? "#d7594c" : accent)
                       : (area.containsMouse ? "#26373d" : "#172328")
        border.width: 1
        border.color: primary ? (danger ? "#ff9488" : Qt.lighter(accent, 1.15)) : "#2b3c42"
        Text {
            id: txt
            anchors.centerIn: parent
            text: btn.label
            font.pixelSize: 11
            font.bold: btn.primary
            color: btn.primary ? (btn.danger ? "#ffffff" : "#0c1316") : "#e7f1f2"
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            enabled: btn.enabled
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: btn.clicked()
        }
    }

    component FilterPill: Rectangle {
        id: pill
        property string label: ""
        property color tint: "#6ff0b5"
        property bool checked: false
        property int count: 0
        property bool locked: false
        signal toggled()
        implicitWidth: row.implicitWidth + 24
        implicitHeight: 32
        radius: 16
        enabled: !locked
        opacity: locked ? 0.55 : 1
        color: checked ? "#1d3034" : (area.containsMouse && !locked ? "#1a272c" : "#131e22")
        border.width: 1
        border.color: checked ? tint : "#2a3b41"
        RowLayout {
            id: row
            anchors.centerIn: parent
            spacing: 6
            Rectangle { width: 8; height: 8; radius: 4; color: pill.tint }
            Text {
                text: pill.label
                font.pixelSize: 11
                font.bold: pill.checked
                color: pill.checked ? "#f2fbfb" : "#b7c8ca"
            }
            Text {
                text: pill.count
                font.pixelSize: 10
                font.bold: true
                color: pill.checked ? pill.tint : "#73878a"
            }
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            enabled: pill.enabled
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: pill.toggled()
        }
    }

    Settings {
        id: saved
        property string route: '[{"wx":2400,"wz":-3088},{"wx":2408,"wz":-3099},{"wx":2395,"wz":-3048}]'
        property bool ore: true
        property bool herb: false
        property bool wood: false
        property int radius: 12
    }

    function save(list) {
        path=list
        saved.route=JSON.stringify(list)
        saved.sync()
    }
    function add(x,z) {
        if (bridge.running || path.length>=64) return
        redo=[]
        save(path.concat([{wx:Math.round(x),wz:Math.round(z)}]))
    }
    function undo() {
        if (!bridge.running && path.length) {
            redo=redo.concat([path[path.length-1]])
            save(path.slice(0,-1))
        }
    }
    function redoLast() {
        if (!bridge.running && redo.length) {
            save(path.concat([redo[redo.length-1]]))
            redo=redo.slice(0,-1)
        }
    }
    function toggle() {
        if (bridge.running) bridge.stop()
        else bridge.start(path,saved.radius,(saved.ore?"1":"0")+(saved.herb?"1":"0")+(saved.wood?"1":"0"))
    }
    function coord(x,z) {return (400+Math.trunc(x/10))+", "+(550+Math.trunc(z/10))}
    function liveCount(kind) {
        let total=0
        let list=info.online ? info.nodes : []
        for (let i=0;i<list.length;i++) if (list[i].live && list[i].kind===kind) total++
        return total
    }
    function stateColor() {
        let s=(info.status||"").toLowerCase()
        if (s.indexOf("bloque")>=0 || s.indexOf("recus")>=0 || s.indexOf("erro")>=0 || s.indexOf("tempo")>=0 || s.indexOf("perdid")>=0) return "#ff8a6b"
        if (s.indexOf("coleta")>=0 || s.indexOf("navegador")>=0 || s.indexOf("procur")>=0 || s.indexOf("destino")>=0) return "#65e6b4"
        return "#8fa3a6"
    }
    function detailText() {
        if (bridge.running) return qsTr("Passo %1 de %2 · %3 removido(s)").arg(info.step).arg(path.length).arg(info.count)
        if (!info.online) return qsTr("Aguardando cliente-rota-1")
        if (!path.length) return qsTr("Clique no mapa para adicionar pontos")
        return qsTr("Rota pronta · %1 removido(s) nesta sessão").arg(info.count)
    }
    function materialIcon(kind,label) {
        let name=(label||"").toLowerCase()
        if (kind==="Ore") {
            if (name.indexOf("cascalho")>=0) return "qrc:/icons/ore_cascalho.png"
            if (name.indexOf("ferro")>=0) return "qrc:/icons/ore_ferro.png"
            if (name.indexOf("carvao")>=0 || name.indexOf("carvão")>=0) return "qrc:/icons/ore_carvao.png"
            return "qrc:/icons/ore_default.png"
        }
        if (kind==="Wood") {
            if (name.indexOf("raiz")>=0) return "qrc:/icons/wood_raiz.png"
            return "qrc:/icons/wood_default.png"
        }
        if (name.indexOf("agerato")>=0 || name.indexOf("agérato")>=0) return "qrc:/icons/herb_agerato.png"
        if (name.indexOf("nectar")>=0 || name.indexOf("néctar")>=0) return "qrc:/icons/herb_nectar.png"
        if (name.indexOf("euforbio")>=0) return "qrc:/icons/herb_euforbio.png"
        if (name.indexOf("emenagoga")>=0) return "qrc:/icons/herb_emenagoga.png"
        return "qrc:/icons/herb_default.png"
    }
    Shortcut {sequence:"Space"; onActivated: root.toggle()}
    Shortcut {sequence:"Ctrl+Z"; onActivated: root.undo()}
    Shortcut {sequence:"Ctrl+Shift+Z"; onActivated: root.redoLast()}
    Shortcut {sequence:"+"; onActivated: viewport.zoomAt(1.3, viewport.width/2, viewport.height/2)}
    Shortcut {sequence:"-"; onActivated: viewport.zoomAt(1/1.3, viewport.width/2, viewport.height/2)}
    Shortcut {sequence:"0"; onActivated: viewport.resetZoom()}
    Shortcut {sequence:"Q";onActivated:root.close()}
    Shortcut {sequence:"?";onActivated:help.open()}
    Dialog {id:help;anchors.centerIn:parent;title:qsTr("Atalhos");standardButtons:Dialog.Ok
        Label {text:qsTr("Espaço · Iniciar / Parar\nCtrl+Z · Desfazer\nCtrl+Shift+Z · Refazer\nRoda / + / - · Zoom\n0 · Enquadrar\nBotão do meio · Arrastar mapa\nQ · Sair")}}
    Dialog {id:clearPlan;anchors.centerIn:parent;title:qsTr("Limpar a rota salva?");standardButtons:Dialog.Ok|Dialog.Cancel
        onAccepted: if(!bridge.running){redo=[];save([])}}

    ColumnLayout {
        anchors.fill:parent; anchors.margins:16; spacing:10
        RowLayout {
            spacing:10
            Rectangle {
                width:38;height:38;radius:11;color:"#152328";border.color:"#2a3d43";border.width:1
                Text {anchors.centerIn:parent;text:"T";color:bridge.accent;font.pixelSize:20;font.bold:true}
            }
            ColumnLayout {
                spacing:0
                Label {text:"TRILHA";font.pixelSize:20;font.bold:true;font.letterSpacing:3;color:bridge.accent}
                Label {text:qsTr("Floresta das Canções");font.pixelSize:11;color:"#8fa3a6"}
            }
            Item {Layout.fillWidth:true}
            Rectangle {
                implicitWidth: onlineRow.implicitWidth+22; implicitHeight:30;radius:15
                color:"#121d21";border.color:"#26383e";border.width:1
                RowLayout {
                    id: onlineRow;anchors.centerIn:parent;spacing:7
                    Rectangle {width:8;height:8;radius:4;color:info.online?"#65e6b4":"#ff8a6b"}
                    Text {text:info.online?qsTr("Online · %1").arg(coord(info.wx,info.wz)):qsTr("Offline");color:info.online?"#cfeeea":"#ffb5a3";font.pixelSize:11;font.bold:true}
                }
            }
            Rectangle {
                width:34;height:34;radius:10;color:helpArea.containsMouse?"#24353b":"#152328";border.color:"#2a3d43";border.width:1
                Text {anchors.centerIn:parent;text:"?";color:"#cfe0e2";font.pixelSize:14;font.bold:true}
                MouseArea {id:helpArea;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:help.open()}
            }
        }

        Rectangle {
            Layout.fillWidth:true; Layout.fillHeight:true
            radius:14;color:"#0d171a";border.color:"#22343a";border.width:1;clip:true
            Item {
                id: viewport
                anchors.fill:parent; anchors.margins:1
                clip:true
                readonly property real base: Math.min(width,height)
                property real zoom: 1
                property real panX: 0
                property real panY: 0
                function clampPan() {
                    let w=base*zoom
                    let mx=w>width?(w-width)/2:0
                    let my=w>height?(w-height)/2:0
                    panX=Math.max(-mx,Math.min(mx,panX))
                    panY=Math.max(-my,Math.min(my,panY))
                }
                function zoomAt(factor,cx,cy) {
                    let z=Math.max(1,Math.min(8,zoom*factor))
                    if (Math.abs(z-zoom)<0.001) return
                    let w0=base*zoom
                    let u=(cx-(width-w0)/2-panX)/w0
                    let v=(cy-(height-w0)/2-panY)/w0
                    zoom=z
                    let w=base*z
                    panX=cx-u*w-(width-w)/2
                    panY=cy-v*w-(height-w)/2
                    clampPan()
                    lines.requestPaint()
                }
                function resetZoom() {
                    zoom=1; panX=0; panY=0
                    lines.requestPaint()
                }
                onWidthChanged: {clampPan(); lines.requestPaint()}
                onHeightChanged: {clampPan(); lines.requestPaint()}
                Item {
                    id: map
                    objectName:"map"
                    width: viewport.base*viewport.zoom; height:width
                    x:(viewport.width-width)/2+viewport.panX
                    y:(viewport.height-height)/2+viewport.panY
                    onWidthChanged: lines.requestPaint()
                    // Recorte nativo 512x512 dos tiles MiniMaps\world: 0,5 px por metro.
                    property real worldLeft: 2002
                    property real worldTop: -2480
                    property real worldSpan: 1024
                    function mx(x){return (x-worldLeft)*width/worldSpan}
                    function my(z){return (worldTop-z)*height/worldSpan}
                    Image {
                        anchors.fill:parent
                        source:"qrc:/floresta.png"
                        smooth:true
                        mipmap:true
                        fillMode:Image.Stretch
                    }
                    MouseArea {
                        anchors.fill:parent
                        acceptedButtons:Qt.LeftButton|Qt.RightButton|Qt.MiddleButton
                        property real startVpX:0
                        property real startVpY:0
                        property real startPanX:0
                        property real startPanY:0
                        onPressed: mouse=>{
                            if (mouse.button===Qt.MiddleButton) {
                                startVpX=map.x+mouse.x; startVpY=map.y+mouse.y
                                startPanX=viewport.panX; startPanY=viewport.panY
                            }
                        }
                        onPositionChanged: mouse=>{
                            if (mouse.buttons & Qt.MiddleButton) {
                                viewport.panX=startPanX+(map.x+mouse.x-startVpX)
                                viewport.panY=startPanY+(map.y+mouse.y-startVpY)
                                viewport.clampPan()
                            }
                        }
                        onClicked: mouse=>{
                            if (mouse.button===Qt.MiddleButton) return
                            if (mouse.button===Qt.RightButton) root.undo()
                            else root.add(map.worldLeft+mouse.x*map.worldSpan/map.width,map.worldTop-mouse.y*map.worldSpan/map.height)
                        }
                        onDoubleClicked: viewport.resetZoom()
                        onWheel: wheel=>{
                            let f=wheel.angleDelta.y>0?1.2:1/1.2
                            viewport.zoomAt(f,map.x+wheel.x,map.y+wheel.y)
                        }
                        cursorShape: pressed && pressedButton===Qt.MiddleButton ? Qt.ClosedHandCursor : Qt.CrossCursor
                    }
                    Canvas {
                        id:lines;anchors.fill:parent
                        Connections {target:root;function onPathChanged(){lines.requestPaint()}}
                        onPaint:{
                            let c=getContext("2d"); c.reset()
                            c.strokeStyle="#fff2b9";c.lineWidth=2;c.beginPath()
                            root.path.forEach((p,i)=>{let x=map.mx(p.wx),y=map.my(p.wz);if(i)c.lineTo(x,y);else c.moveTo(x,y)})
                            c.stroke()
                        }
                    }
                    Repeater {
                        model:info.online?info.nodes:[]
                        delegate: Rectangle {
                            // Área de surgimento: o nó pode reaparecer em outro ponto próximo.
                            visible:modelData.live
                            x:map.mx(modelData.wx)-width/2;y:map.my(modelData.wz)-height/2
                            width:map.width*25/map.worldSpan;height:width;radius:width/2;color:"transparent"
                            border.color:modelData.kind==="Ore"?"#77ffbc65":modelData.kind==="Wood"?"#77cdadff":"#7763f4b2"
                            border.width:1.5
                        }
                    }
                    Repeater {
                        model:info.online?info.nodes:[]
                        delegate: Image {
                            required property var modelData
                            source:root.materialIcon(modelData.kind,modelData.label)
                            x:map.mx(modelData.wx)-width/2;y:map.my(modelData.wz)-height/2
                            width:22;height:22
                            smooth:true;mipmap:true
                            opacity:modelData.live?1:0.38
                            ToolTip.visible:hover.hovered
                            ToolTip.text:modelData.label+(modelData.live?"":" · histórico")
                            HoverHandler {id:hover}
                            TapHandler {onTapped:root.add(modelData.wx,modelData.wz)}
                        }
                    }
                    Repeater {
                        model:root.path
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            x:map.mx(modelData.wx)-10;y:map.my(modelData.wz)-10;width:20;height:20;radius:10
                            color:bridge.running && info.step===index+1?"#ffc257":(bridge.running && info.step>index+1?"#65e6b4":"#17222b")
                            border.color:"#fff2b9"
                            Label {anchors.centerIn:parent;text:index+1;font.bold:true;font.pixelSize:11;color:parent.color==="#ffc257"||parent.color==="#65e6b4"?"black":"white"}
                        }
                    }
                    Rectangle {
                        visible:info.online===true && width>0 && height>0 && x>=-width/2 && y>=-width/2 && x<=map.width-width/2 && y<=map.height-height/2
                        x:map.mx(info.wx)-width/2;y:map.my(info.wz)-height/2
                        width:saved.radius*2*map.width/map.worldSpan;height:width;radius:width/2;color:"#2243caff";border.color:"#70dcff"
                        Rectangle {anchors.centerIn:parent;width:8;height:8;radius:4;color:"#43caff";border.color:"white";border.width:1}
                    }
                }
                Rectangle {
                    visible:bridge.running
                    anchors.top:parent.top;anchors.left:parent.left;anchors.margins:10
                    width:runPill.implicitWidth+20;height:28;radius:14
                    color:"#dd0d1518";border.color:"#33474e";border.width:1
                    RowLayout {
                        id:runPill;anchors.centerIn:parent;spacing:7
                        Rectangle {width:7;height:7;radius:4;color:"#65e6b4"}
                        Text {text:qsTr("Passo %1 / %2 · %3 coletado(s)").arg(info.step).arg(path.length).arg(info.count);color:"#eaf6f6";font.pixelSize:11;font.bold:true}
                    }
                }
                Column {
                    anchors.top:parent.top; anchors.right:parent.right; anchors.margins:9; spacing:5; z:20
                    Rectangle {
                        objectName:"zoomIn";width:38;height:34;radius:10
                        color:zIn.containsMouse?"#33454c":"#dd162327";border.color:"#3a4d54"
                        Text {anchors.centerIn:parent;text:"+";color:"#f2fbfb";font.pixelSize:22;font.bold:true}
                        MouseArea {id:zIn;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                            onClicked:viewport.zoomAt(1.3,viewport.width/2,viewport.height/2)}
                    }
                    Rectangle {
                        objectName:"zoomOut";width:38;height:34;radius:10
                        color:zOut.containsMouse?"#33454c":"#dd162327";border.color:"#3a4d54"
                        Text {anchors.centerIn:parent;text:"−";color:"#f2fbfb";font.pixelSize:22;font.bold:true}
                        MouseArea {id:zOut;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                            onClicked:viewport.zoomAt(1/1.3,viewport.width/2,viewport.height/2)}
                    }
                    Rectangle {
                        objectName:"zoomReset";width:38;height:28;radius:10
                        color:zFit.containsMouse?"#33454c":"#dd162327";border.color:"#3a4d54"
                        Text {anchors.centerIn:parent;text:viewport.zoom>1.01?viewport.zoom.toFixed(1)+"×":"1:1";color:"#f2fbfb";font.pixelSize:10;font.bold:true}
                        MouseArea {id:zFit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                            onClicked:viewport.resetZoom()}
                    }
                }
                Label {
                    anchors.left:parent.left;anchors.bottom:parent.bottom;anchors.margins:9
                    text:qsTr("%1% · roda: zoom · botão do meio: arrastar").arg(Math.round(viewport.zoom*100))
                    color:"#cfe0e2";font.pixelSize:10;padding:5
                    background:Rectangle {color:"#cc0b1215";radius:4}
                }
            }
        }

        Rectangle {
            Layout.fillWidth:true; radius:12; color:"#111c20"; border.color:"#1f2f34"; border.width:1
            implicitHeight: 48
            RowLayout {
                anchors.fill:parent; anchors.leftMargin:14; anchors.rightMargin:9; spacing:6
                Label {text:qsTr("ROTA");font.pixelSize:9;font.bold:true;font.letterSpacing:1.5;color:"#7e9397"}
                Label {text:path.length===0?qsTr("nenhum ponto"):qsTr("%1 ponto(s)").arg(path.length);Layout.fillWidth:true;color:"#dfe9ea";font.pixelSize:12}
                SoftButton {objectName:"undo";label:qsTr("Desfazer");accent:bridge.accent;enabled:!bridge.running && !!path && path.length>0;onClicked:root.undo()}
                SoftButton {objectName:"redo";label:qsTr("Refazer");accent:bridge.accent;enabled:!bridge.running && !!redo && redo.length>0;onClicked:root.redoLast()}
                SoftButton {objectName:"clear";label:qsTr("Limpar");accent:bridge.accent;enabled:!bridge.running && !!path && path.length>0;onClicked:clearPlan.open()}
            }
        }

        Rectangle {
            Layout.fillWidth:true; radius:12; color:"#111c20"; border.color:"#1f2f34"; border.width:1
            implicitHeight: 54
            RowLayout {
                anchors.fill:parent; anchors.leftMargin:14; anchors.rightMargin:12; spacing:8
                FilterPill {label:qsTr("Minério");tint:"#ffb86b";checked:saved.ore;count:root.liveCount("Ore");locked:bridge.running;onToggled:saved.ore=!saved.ore}
                FilterPill {label:qsTr("Erva");tint:"#6ff0b5";checked:saved.herb;count:root.liveCount("Herb");locked:bridge.running;onToggled:saved.herb=!saved.herb}
                FilterPill {label:qsTr("Madeira");tint:"#c7a8ff";checked:saved.wood;count:root.liveCount("Wood");locked:bridge.running;onToggled:saved.wood=!saved.wood}
                Item {Layout.fillWidth:true}
                Label {text:qsTr("RAIO");font.pixelSize:9;font.bold:true;font.letterSpacing:1.2;color:"#7e9397"}
                Slider {from:5;to:30;stepSize:1;value:saved.radius;Layout.preferredWidth:105;Layout.minimumWidth:70
                    enabled:!bridge.running;onMoved:saved.radius=Math.round(value);Material.accent:bridge.accent}
                Label {text:saved.radius+" m";color:"#e7f0f1";font.pixelSize:12;font.bold:true;Layout.preferredWidth:34;horizontalAlignment:Text.AlignRight}
            }
        }

        Rectangle {
            Layout.fillWidth:true; radius:14; color:"#111c20"; border.color:"#22343a"; border.width:1
            implicitHeight: 76
            RowLayout {
                anchors.fill:parent; anchors.margins:14; spacing:12
                Rectangle {width:10;height:10;radius:5;color:root.stateColor()}
                ColumnLayout {
                    Layout.fillWidth:true; spacing:2
                    Label {text:info.status||qsTr("Parado");color:"#f2f9f9";font.pixelSize:15;font.bold:true;elide:Text.ElideRight;Layout.fillWidth:true}
                    Label {text:root.detailText();color:"#8fa3a6";font.pixelSize:11;elide:Text.ElideRight;Layout.fillWidth:true}
                }
                SoftButton {
                    objectName:"run";label:bridge.running?qsTr("Parar"):qsTr("Iniciar")
                    primary:true;danger:bridge.running;accent:bridge.accent
                    Layout.preferredWidth:112;Layout.preferredHeight:42
                    enabled: bridge.running || (info.online===true && !!path && path.length>0)
                    onClicked:root.toggle()
                }
            }
        }
    }
}
