import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Graphics Studio > Edit, Data (Premiere 25's data-driven templates):
// the graphic's fields, a spreadsheet linked to them, one graphic per row,
// and charts from a column of numbers. Fields a column fills show its
// value, locked; the rest edit in place (numbers as hot text, colors as a
// hex value with a swatch).
ColumnLayout {
    id: sheet
    property int graphicId: 0
    // The graphic's clip map: a new one (any edit) re-reads the fields.
    property var graphic: ({})
    spacing: 4

    readonly property var item: graphic.item || ({})
    readonly property string dataPath: item.dataPath || ""
    readonly property var dataMap: item.dataMap || ({})
    readonly property var fields: { graphic; return graphicId ? timeline.templateFields(graphicId) : [] }
    // The linked sheet, read when the link changes, not on every edit.
    property var table: null
    onDataPathChanged: table = dataPath !== "" ? timeline.readDataTable(dataPath) : null
    Component.onCompleted: table = dataPath !== "" ? timeline.readDataTable(dataPath) : null
    // Charts: the sheet picked for a new chart.
    property var chartTable: null
    property string chartPath: ""

    function linkFile() {
        const id = graphicId
        win.chooseFile(false, qsTr("Link Spreadsheet"), "", qsTr("Spreadsheets"), ["*.csv", "*.tsv", "*.tab", "*.txt"],
                       (p) => timeline.linkDataTable(id, p, 0))
    }
    function mapField(name, column) {
        const map = Object.assign({}, dataMap)
        map[name] = column
        timeline.linkDataTable(graphicId, dataPath, item.dataRow || 0, map)
    }
    function chooseChart() {
        win.chooseFile(false, qsTr("Chart from Spreadsheet"), "", qsTr("Spreadsheets"), ["*.csv", "*.tsv", "*.tab", "*.txt"], (p) => {
            sheet.chartPath = p
            sheet.chartTable = timeline.readDataTable(p)
        })
    }

    Text {
        Layout.topMargin: 8
        text: qsTr("Data")
        color: Style.textDim
        font.pixelSize: Style.small
        font.weight: Font.DemiBold
    }
    RowLayout {
        visible: sheet.graphicId !== 0
        Layout.fillWidth: true
        spacing: 6
        PButton {
            objectName: "dataLink"
            visible: sheet.dataPath === ""
            text: qsTr("Link Spreadsheet…")
            onClicked: sheet.linkFile()
        }
        Text {
            visible: sheet.dataPath !== ""
            Layout.fillWidth: true
            text: sheet.dataPath.split("/").pop()
            color: Style.text
            font.pixelSize: Style.small
            elide: Text.ElideMiddle
        }
        PComboBox {
            objectName: "dataRow"
            visible: sheet.dataPath !== "" && !!sheet.table
            Layout.preferredWidth: 130
            boxed: true
            model: sheet.table ? sheet.table.rows.map((r, i) => (i + 1) + "  " + (r[0] || "")) : []
            currentIndex: sheet.item.dataRow || 0
            onActivated: (index) => timeline.linkDataTable(sheet.graphicId, sheet.dataPath, index, sheet.dataMap)
        }
        // Read the sheet again after it was edited elsewhere (it is read only
        // when the link changes), and re-apply the row to the graphic.
        IconButton {
            objectName: "dataReload"
            visible: sheet.dataPath !== ""
            icon: "undo"; iconSize: 12
            tip: qsTr("Reload the spreadsheet")
            onClicked: {
                sheet.table = timeline.readDataTable(sheet.dataPath)
                timeline.linkDataTable(sheet.graphicId, sheet.dataPath, sheet.item.dataRow || 0, sheet.dataMap)
            }
        }
        IconButton {
            objectName: "dataUnlink"
            visible: sheet.dataPath !== ""
            icon: "trash"; iconSize: 12
            tip: qsTr("Unlink the spreadsheet (the values stay)")
            onClicked: timeline.linkDataTable(sheet.graphicId, "", 0)
        }
    }
    PButton {
        objectName: "dataPerRow"
        visible: sheet.dataPath !== "" && !!sheet.table
        text: qsTr("One Graphic per Row")
        onClicked: timeline.graphicsFromDataTable(sheet.graphicId, sheet.dataPath, sheet.dataMap)
    }
    // Keyed by count: rows read their field, so an edit (a hot-text drag)
    // updates them in place rather than rebuilding them under the pointer.
    Repeater {
        model: sheet.fields.length
        RowLayout {
            id: fieldRow
            required property int index
            readonly property var modelData: sheet.fields[index] || ({ name: "", kind: "", value: "", column: "" })
            readonly property bool mapped: modelData.column !== ""
            Layout.fillWidth: true
            spacing: 6
            Text {
                Layout.preferredWidth: 110
                text: fieldRow.modelData.name
                color: Style.textDim
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            // Mapped: the column's value, locked.
            Icon { visible: fieldRow.mapped; name: "lock"; size: 11; color: Style.textFaint }
            Text {
                objectName: "dataValue_" + fieldRow.modelData.name
                visible: fieldRow.mapped
                Layout.fillWidth: true
                text: fieldRow.modelData.kind === "media" ? String(fieldRow.modelData.value).split("/").pop() : String(fieldRow.modelData.value)
                color: Style.text
                font.pixelSize: Style.small
                elide: Text.ElideRight
            }
            // Free: edit in place.
            PTextField {
                objectName: "dataText_" + fieldRow.modelData.name
                visible: !fieldRow.mapped && fieldRow.modelData.kind === "text"
                Layout.fillWidth: true
                text: fieldRow.modelData.kind === "text" ? fieldRow.modelData.value : ""
                onEditingFinished: if (text !== fieldRow.modelData.value) timeline.setTemplateField(sheet.graphicId, fieldRow.modelData.name, text)
            }
            HotNumber {
                objectName: "dataNumber_" + fieldRow.modelData.name
                visible: !fieldRow.mapped && fieldRow.modelData.kind === "number"
                Layout.fillWidth: true
                value: fieldRow.modelData.kind === "number" ? fieldRow.modelData.value : 0
                // The field's own range and decimals when it has them; a
                // fractional value keeps two places (it rounded, and nothing
                // below 0 could be entered).
                from: fieldRow.modelData.min !== undefined ? fieldRow.modelData.min : -1e9
                to: fieldRow.modelData.max !== undefined ? fieldRow.modelData.max : 1e9
                decimals: fieldRow.modelData.decimals !== undefined ? fieldRow.modelData.decimals
                          : Number.isInteger(Number(fieldRow.modelData.value)) ? 0 : 2
                onEdited: (v) => timeline.setTemplateField(sheet.graphicId, fieldRow.modelData.name, String(v))
            }
            PTextField {
                objectName: "dataColor_" + fieldRow.modelData.name
                visible: !fieldRow.mapped && fieldRow.modelData.kind === "color"
                Layout.preferredWidth: 80
                text: fieldRow.modelData.kind === "color" ? fieldRow.modelData.value : ""
                onEditingFinished: if (text !== fieldRow.modelData.value) timeline.setTemplateField(sheet.graphicId, fieldRow.modelData.name, text)
            }
            ColorSwatch {
                visible: !fieldRow.mapped && fieldRow.modelData.kind === "color"
                value: fieldRow.modelData.kind === "color" ? fieldRow.modelData.value : "#ffffff"
                onEdited: (v) => timeline.setTemplateField(sheet.graphicId, fieldRow.modelData.name, v)
            }
            // Media Replacement: another picture or video in the layer's place.
            PButton {
                objectName: "dataMedia_" + fieldRow.modelData.name
                visible: !fieldRow.mapped && fieldRow.modelData.kind === "media"
                Layout.fillWidth: true
                text: String(fieldRow.modelData.value).split("/").pop() || qsTr("Replace…")
                onClicked: {
                    const id = sheet.graphicId, name = fieldRow.modelData.name
                    win.chooseFile(false, qsTr("Replace Media"), "", qsTr("Pictures and video"),
                                   ["*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp", "*.tif", "*.tiff", "*.svg", "*.heic", "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.exr", "*.dpx", "*.jp2", "*.mp4", "*.mov", "*.mkv", "*.webm"],
                                   (p) => timeline.setTemplateField(id, name, p))
                }
            }
            // Linked: which column fills it.
            PComboBox {
                objectName: "dataColumn_" + fieldRow.modelData.name
                visible: sheet.dataPath !== "" && !!sheet.table
                Layout.preferredWidth: 90
                model: sheet.table ? ["—"].concat(sheet.table.columns) : []
                currentIndex: sheet.table ? Math.max(0, sheet.table.columns.indexOf(fieldRow.modelData.column) + 1) : 0
                onActivated: (index) => sheet.mapField(fieldRow.modelData.name, index === 0 ? "" : sheet.table.columns[index - 1])
            }
        }
    }
    // Charts.
    PButton {
        objectName: "dataChart"
        text: qsTr("New Chart from Spreadsheet…")
        onClicked: sheet.chooseChart()
    }
    RowLayout {
        visible: !!sheet.chartTable
        Layout.fillWidth: true
        spacing: 6
        readonly property var numberColumns: sheet.chartTable ? sheet.chartTable.columns.filter((c, i) => sheet.chartTable.types[i] === "number") : []
        PComboBox {
            id: chartLabels
            objectName: "chartLabels"
            Layout.fillWidth: true
            boxed: true
            model: sheet.chartTable ? [qsTr("No labels")].concat(sheet.chartTable.columns) : []
            currentIndex: sheet.chartTable && sheet.chartTable.columns.length > 1 ? 1 : 0
        }
        PComboBox {
            id: chartValues
            objectName: "chartValues"
            Layout.fillWidth: true
            boxed: true
            model: parent.numberColumns
        }
        PComboBox {
            id: chartKind
            objectName: "chartKind"
            Layout.preferredWidth: 70
            boxed: true
            model: [qsTr("Bars"), qsTr("Line")]
        }
        PButton {
            objectName: "chartCreate"
            text: qsTr("Create")
            enabled: parent.numberColumns.length > 0
            onClicked: {
                const id = timeline.addDataChart(sheet.chartPath, chartLabels.currentIndex - 1, sheet.chartTable.columns.indexOf(parent.numberColumns[chartValues.currentIndex]),
                                                 chartKind.currentIndex === 1, program.position)
                if (id) {
                    timeline.selectIds([id])
                    sheet.chartTable = null
                }
            }
        }
    }
}
