
let currentSensor = "";
let currentType = "";
let currentTitle = "";
let currentSeries = "";
let currentUnit = "";

window.onload = function()
{
    updateSensorsStatus();
};

async function updateSensorsStatus()
{
    const response = await fetch("/status");

    const data = await response.json();

    let hasOffline = false;

    data.sensors.forEach(sensor =>
    {
        const container = document.getElementById(sensor.name);

        if (!container)
            return;

        if(sensor.status === false)
        {
            container.classList.add("offline");
            hasOffline = true;
        }
        else
        {
            container.classList.remove("offline");
        }
    });

    if(hasOffline)
    {
        document.body.classList.add("alarm");
    }
    else
    {
        document.body.classList.remove("alarm");
    }
}




// Создаем график
const chartDom = document.getElementById("main");
const myChart = echarts.init(chartDom);

// Шаблон графика
let option = {
    title: {
        text: "Данные датчика"
    },

    tooltip: {
        trigger: "axis"
    },

    xAxis: {
        type: "category",
        data: []
    },

    yAxis: {
        type: "value",
        name: ""
    },

    series: [
        {
            name: "",
            type: "line",
            data: []
        }
    ]
};


window.addEventListener("DOMContentLoaded", () => {

    // Нажатие на кнопку датчика
    document.querySelectorAll(".sensor-button").forEach(element => {

        element.addEventListener("click", function () {

            let name = element.getAttribute("id_sensor");
            let type_get_value = element.getAttribute("type");

            currentSensor = name;

            currentType = (type_get_value == "Temperature")
                ? "temperature"
                : "humidity";

            currentTitle = (type_get_value == "Temperature")
                ? `Температура датчика ${name}`
                : `Влажность датчика ${name}`;

            currentSeries = type_get_value;

            currentUnit = (type_get_value == "Temperature")
                ? "°C"
                : "%";

            // Показываем выбор периода
            document.getElementById("periodPanel").style.display = "block";

            getSensorDataByPeriod(
                currentSensor,
                currentType,
                currentTitle,
                currentSeries,
                currentUnit
            );

        });

    });

    // Изменение диапазона
    document.getElementById("period").addEventListener("change", function () {

        if(currentSensor == "")
            return;

        getSensorDataByPeriod(
            currentSensor,
            currentType,
            currentTitle,
            currentSeries,
            currentUnit
        );

    });

});


function getSensorDataByPeriod(name, type, title, seriesName, unit)
{
    let period = document.getElementById("period").value;

    fetch("/sensor?name=" + name +
          "&type=" + type +
          "&period=" + period)

    .then(response => response.json())

    .then(json => {

        if(!json.time || json.time.length === 0){

            myChart.clear();

            myChart.setOption({

                title: {
                    text: "Данных нет"
                },

                tooltip: {
                    trigger: "axis"
                },

                xAxis: {
                    show: false
                },

                yAxis: {
                    show: false
                },

                series: []

            });

            return;
        }

        option.title.text = title;

        option.xAxis.data = json.time;

        option.yAxis.name = unit;

        option.series[0].name = seriesName;

        option.series[0].data = json[type];

        myChart.clear();

        myChart.setOption(option);

    })

    .catch(error => {

        console.error("Ошибка получения данных:", error);

    });

}

// Изменение размера окна
window.addEventListener("resize", function () {

    myChart.resize();

});


setInterval(updateSensorsStatus, 5000);


