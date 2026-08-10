#include <thread>
#include <vector>
#include <chrono>

#include "include\SensorsDB.h"



constexpr std::size_t MAX_LOG_FILES = 9;
const unsigned int MAX_LOG_FILE_SIZE = 10500000; //10 МБ
constexpr int MAX_PATH_LEN = 260; //длина пути

HANDLE hEventLog = RegisterEventSource(NULL, TEXT("Sensor_Monitoring_System"));
wchar_t path_project[MAX_PATH_LEN];

std::mutex sensors_mutex;
bool running = true; //переменная запускает/останавливает дочерний поток Переподключения сенсоров

std::atomic<bool> StopServer{false}; //переменная, которая устанавливается при выполнении функции-обработчика ConsoleHandler

//Выполняется при требовании завершить работу сервера
BOOL WINAPI ConsoleHandler(DWORD signal)
{
    StopServer = true;
    return true;
}

//Структура хранения Web-контента
struct PageContent {
    std::string html, style, script, echarts;
};


bool SwitchToDirectory(std::wstring target_directory)
{
    std::wstring new_path = (path_project + target_directory);

    return SetCurrentDirectoryW(new_path.c_str()) != 0;
}

bool DefiningNextLogFile(HANDLE &hLogFile, int &current_count_log_file, WIN32_FIND_DATAW &latest_logfile_data, WIN32_FIND_DATAW &oldest_logfile_data, ErrorInfo &error)
{
    std::wstring pattern_logfilename = L"log_.txt"; // шаблон
    char number_next_logfile = 0;
    const int digit_offset = 48;

    // определение порядкового номера для следующего LogFile
    if(current_count_log_file == MAX_LOG_FILES){ 
        number_next_logfile = '1';
    }
    else{ 
        number_next_logfile = (char)(current_count_log_file + digit_offset + 1);
    }

    //добавление номера в шаблон
    pattern_logfilename.insert(4,1,number_next_logfile);

    //Определение использование текущего файла,создания нового файла или перезапись старого
    if(latest_logfile_data.nFileSizeLow > MAX_LOG_FILE_SIZE){
        if(current_count_log_file == MAX_LOG_FILES){//Открываем старый файл, если достигли максимального количества лог-файлов
            hLogFile = CreateFileW(oldest_logfile_data.cFileName, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,0);
        }
        else{ // открываем новый
            hLogFile = CreateFileW(pattern_logfilename.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,0);
        }
        if(hLogFile == INVALID_HANDLE_VALUE){
            CloseHandle(hLogFile);
            error.SetErrorWinApi(GetLastError(),"CreateFileW error at DefiningNextLogFile");
            return false;
        }
    }
    else{
        // Используем текущий файф, так как еще не достигнут MAX_LOG_FILE_SIZE
        hLogFile = CreateFileW(latest_logfile_data.cFileName, FILE_APPEND_DATA , FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,0);
            if(hLogFile == INVALID_HANDLE_VALUE){
                CloseHandle(hLogFile);
                error.SetErrorWinApi(GetLastError(), "CreateFileW error at DefiningNextLogFile");
                return false;
        }
    }

    return true;
}

bool OpenLogFile(HANDLE &hLogFile, ErrorInfo &error)
{
    int current_number_log_files = 0;
    WIN32_FIND_DATAW latest_logfile_data{}, oldest_logfile_data{}, candidate_log_data{};

    //Переход в директорию с лог-файлами
    if(!SwitchToDirectory(L"\\Log")){ 
        error.SetErrorWinApi(GetLastError(), "SwitchToDirectory to Log at OpenLogFile");
        return false;
    }
     
    //получение первого файла из деректории
    HANDLE hSearch = FindFirstFileW(L"log_*.txt", &latest_logfile_data); 
    if(hSearch == INVALID_HANDLE_VALUE){
        error.SetErrorWinApi(GetLastError(),"error find log_*.txt at OpenLogFile");
        return false;
    }
    current_number_log_files++;
    
    //самый новый лог файл = самый старый лог файл
    oldest_logfile_data = latest_logfile_data;
    
    // Выполняется определение самого нового лог-файла и самого старого лог-файла
    while(FindNextFileW(hSearch, &candidate_log_data) != false)
    {   
        int res = CompareFileTime(&candidate_log_data.ftLastWriteTime, &latest_logfile_data.ftLastWriteTime);
        //candidate_log_data современнее чем текущий latest_logfile_data
        if(res > 0) {latest_logfile_data = candidate_log_data; } 
        
        res = CompareFileTime(&candidate_log_data.ftLastWriteTime, &oldest_logfile_data.ftLastWriteTime);
        //candidate_log_data старше чем текущий oldest_logfile_data
        if(res < 0) {oldest_logfile_data = candidate_log_data; } 

        current_number_log_files++;
    }

    // Проверка корректности завершения функции FindNextFileW 
    if(GetLastError() != ERROR_NO_MORE_FILES){ 
        FindClose(hSearch);
        error.SetErrorWinApi(GetLastError(), "FindNextFileW error at OpenLogFile");
        return false;
    }

    if(!DefiningNextLogFile(hLogFile, current_number_log_files, latest_logfile_data, oldest_logfile_data, error)){
        FindClose(hSearch);
        // уже будет установлена ошибка внутри DefiningNextLogFile
        return false;
    }

    //Возвращаемся в корень проекта
    if(!SwitchToDirectory(L"")){ 
        FindClose(hSearch);
        error.SetErrorWinApi(GetLastError(), "SwitchToDirectory root of the project at OpenLogFile");
        return false;
    }   

    if(!FindClose(hSearch)){
        error.SetErrorWinApi(GetLastError(),"FindClose() at OpenLogFile");
        return false;
    }

    return true;
}

bool ReadAndParseLines(HANDLE &hFile, std::vector<SensorsInfo>& sensors, ErrorInfo &error)
{
    constexpr DWORD len_buffer = 40; // Помещается с запасом имя + ip:port
    DWORD pos_next_line = 0, CRLF = 2;
    DWORD result_read = 1; //чтобы прошли первую итерацию while
    SensorsInfo tmp; // Записываем сначала в объект, потом его копируем в sensors[i]
    char buffer[len_buffer];
    DWORD separator_index = 0;

    //выделяем сразу 30 объектов для оптимизации но size остается 0
    sensors.reserve(30);

    while(result_read){
        if(ReadFile(hFile, buffer, len_buffer, &result_read, nullptr) == false){ 
            error.SetErrorWinApi(GetLastError(), "File reading error Sensors.txt");
            return false;
        }
        buffer[result_read] = '\0';

        //Парсим прочитанные данные
        for(DWORD i=0; i < result_read; i++){
            if(buffer[i] == '|'){
                //Записываем name
                separator_index = i;
                tmp.SetName(buffer, i);
            }
            if(buffer[i] == ':'){
                //Записываем ip
                tmp.SetIp(buffer+separator_index+1, i-separator_index-1);
                separator_index = i;
            }
            if(buffer[i] == '\n'){
                //устанавливаем позиция на следующую строку
                pos_next_line += i + 1;

                //использовать SetFilePointerEx для больших файлов > 4 Гб
                if(SetFilePointer(hFile, pos_next_line, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER){
                    error.SetErrorWinApi(GetLastError(), "Error SetFilePointer() at Sensors.txt");
                    return false;
                }

                //Записываем port
                tmp.SetPort(buffer+separator_index+1,i-separator_index-CRLF);
                
                sensors.push_back(tmp);
                continue;
            } 
        }
    }

    return true;
}

bool LoadSensorsFromFile(std::vector<SensorsInfo>& sensors, ErrorInfo &error)
{
    //W - UNICODE в имени пути. L"name" - строковый литерал, имеющий тип wchar_t
    HANDLE hFile = CreateFileW(L"Sensors.txt", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,0);
    if(hFile == INVALID_HANDLE_VALUE){
        error.SetErrorWinApi(GetLastError(), "Sensors.txt");
        return false;
    }

    //Читает и записываем данные в sockets
    if(!ReadAndParseLines(hFile, sensors, error)){
        CloseHandle(hFile);
        return false;
    }
   
    // Без проверки, если не закроется, все равно вызывается 1 раз.
    CloseHandle(hFile);
    return true;
}

bool ConnectingToSensors(std::vector<SensorsInfo>& sensors, ErrorInfo &error)
{
    struct sockaddr_in sensor_socket;
    SOCKET tmp_sock;
    sensor_socket.sin_family = AF_INET;
    
    for(unsigned int i = 0; i < sensors.size(); i++){
        tmp_sock = socket(AF_INET, SOCK_STREAM, 0);
        if(tmp_sock == INVALID_SOCKET){
            error.SetErrorSocket(WSAGetLastError());
            return false;
        }
        sensors[i].SetSocket(tmp_sock);
        sensor_socket.sin_port = htons(atoi(sensors[i].GetPort()));
        sensor_socket.sin_addr.s_addr = inet_addr(sensors[i].GetIp());

        if(connect(sensors[i].GetSocket(), (struct sockaddr*)&sensor_socket, sizeof(sensor_socket)) != 0){
            sensors[i].SetError(SensorsInfo::TypeError::CONNECTION, WSAGetLastError(), std::time(nullptr));
        }
    }

    return true;
}

void AnalizeReturnValueWriteError(ErrorInfo::Result log_status, HANDLE &hLogFile, HANDLE &hEventLog, ErrorInfo &error)
{   
    if(log_status == ErrorInfo::Result::FAILED){//ошибка записи в лог-файл
        CloseHandle(hLogFile);
        //в дальнейщем все ошибки буду записываться в hEventLog
        hLogFile = INVALID_HANDLE_VALUE;
    }
    else if(log_status == ErrorInfo::Result::FILE_SIZE_EXCEEDED){//превышен максимальный размер одного лог-файла
        CloseHandle(hLogFile);
        //открываем следующий лог-файл
        if(OpenLogFile(hLogFile, error) == false){
            hLogFile = INVALID_HANDLE_VALUE;
            //Сразу пишем в hEventLog
            //ошибка будет установлена в OpenLogFile
            error.LogApplicationError(hLogFile, hEventLog);
            //здесь результат не проверяю, так как запись идет в hEventLog(системный лог), ошибки с запись крайне редкие
        }
    }
}

void ReconnectingToSensors(HANDLE &hLogFile, std::vector<SensorsInfo>& sensors, ErrorInfo &error)
{
    struct sockaddr_in sensor_socket;
    sensor_socket.sin_family = AF_INET;
    SOCKET tmp_sock;
    ErrorInfo::Result log_status;
    std::vector<SensorsInfo> one; // будет хранить 1 сенсор, чтобы отправить его в error.LogSensorConnectionError()
    

    while(running){
        //проход по всем сенсорам
        for(unsigned int i=0; i < sensors.size(); i++){
            if(sensors[i].GetTypeError() == SensorsInfo::TypeError::NO_ERROR_SOCKET){
                continue;
            }
            //Если есть ошибка при передаче/получения
            if(sensors[i].GetTypeError() == SensorsInfo::TypeError::SENDING || sensors[i].GetTypeError() == SensorsInfo::TypeError::RECEIVING){
                //добавляем в std::vector<SensorsInfo>
                one.push_back(sensors[i]);
                //Будет записан только один сенсор
                log_status = error.LogSensorConnectionError(one, hLogFile, hEventLog);
                if(hLogFile != INVALID_HANDLE_VALUE)
                    AnalizeReturnValueWriteError(log_status, hLogFile, hEventLog, error);
            }

            //Дальше ошибка меняется на CONNECTING или NO_ERROR_SOCKET

            tmp_sock = socket(AF_INET, SOCK_STREAM, 0);
            if(tmp_sock == INVALID_SOCKET){
                error.SetErrorSocket(WSAGetLastError());
                running = false;
                return ;
            }
            //устанавливаем новый сокет для сенсора
            sensors[i].SetSocket(tmp_sock);
            sensor_socket.sin_port = htons(atoi(sensors[i].GetPort()));
            sensor_socket.sin_addr.s_addr = inet_addr(sensors[i].GetIp());

            if(connect(sensors[i].GetSocket(), (struct sockaddr*)&sensor_socket, sizeof(sensor_socket)) != 0){
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::CONNECTION, WSAGetLastError(), std::time(nullptr));
                sensors_mutex.unlock();
            }
            else{
                //удалось подключиться
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::NO_ERROR_SOCKET, 0, std::time(nullptr));
                sensors_mutex.unlock();
            }
        }
        //Логируем ошибку при подключении к сенсорам
        log_status = error.LogSensorConnectionError(sensors, hLogFile, hEventLog);
        if(hLogFile != INVALID_HANDLE_VALUE)
            AnalizeReturnValueWriteError(log_status, hLogFile, hEventLog, error);

        Sleep(5000); //следующая попытка подключения через 5 секунд
    }
    
}

void AnalyzeRequestBody(char *buffer, int len, const char* &name, const char* &temperature, const char* &humidity)
{
    bool CRLF = false;
    int i;
    char *end_next_value;

    //поиск начала тела ответа
    for(i = 0; i < len; i++){
        if(buffer[i] == '\n'){
            if(!CRLF){
                CRLF = true;
                continue;
            }
            i+=1;
            //нашли CRLFCRLF
            break;
        }
        if(buffer[i] != '\r'){
            CRLF = false;
        }
    }

    temperature = buffer+i;
    end_next_value = strchr(buffer+i, ' ');
    *end_next_value = '\0';

    humidity = end_next_value+1;
    end_next_value = strchr(end_next_value+1, ' ');
    *end_next_value = '\0';

    name = end_next_value+1;
    end_next_value = strchr(end_next_value+1, '\0');
    *end_next_value = '\0';

}

bool ReadFileForWebInterface(const char *filename, char* &buffer, const int &len_buffer, DWORD &result_read, ErrorInfo &error)
{
    HANDLE hFile;
    
    hFile = CreateFileA(filename, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,0);
    if(hFile == INVALID_HANDLE_VALUE){
        error.SetErrorWinApi(GetLastError(), "CreateFileW error at ReadFileForWebInterface");
        return false;
    }
    if(ReadFile(hFile, buffer, len_buffer, &result_read, NULL) == false){
        CloseHandle(hFile);
        error.SetErrorWinApi(GetLastError(), "ReadFile error at ReadFileForWebInterface");
        return false;
    }
    CloseHandle(hFile);
    buffer[result_read] = '\0';

    return true;
}

bool PreparingWebInterface(std::vector<SensorsInfo>& sockets, PageContent &main_web_page_components, ErrorInfo &error)
{
    char *buffer = nullptr;
    constexpr int len_buffer = 1000000;
    DWORD result_read;

    int pos_id = 36; // позиция в button_template для добавления id в fieldset
    int pos_legend = 50;// позиция в button_template для добавления имени в <legend></legend>
    int pos_button_temp = 82;// позиция в button_template для добавления в имени в button id_sensor для Temperature
    int pos_button_hum = 187;// позиция в button_template для добавления в имени в button id_sensor для Humidity
    
    std::string ready_button;
    std::string button_template = "\t\t<fieldset class=\"sensor-card\" id=\"\">\r\n"
        "\t\t<legend></legend>\r\n"
        "\t\t<button id_sensor=\"\" type=\"Temperature\" class=\"sensor-btn sensor-button temp\"> Temperature  </button>\r\n"
        "\t\t<button id_sensor=\"\" type=\"Humidity\" class=\"sensor-btn sensor-button hum\"> Humidity  </button>\r\n"
        "\t\t</fieldset>\r\n\r\n";


    buffer = new char[len_buffer];
    if(buffer == nullptr){
        error.SetErrorWinApi(GetLastError(), "error new allocate buffer at PreparingWebInterface");
        return false;
    }

    //Меняем директорию где содержатся данные для Web интерфейса
    if(SwitchToDirectory(L"\\Web") == false){
        delete [] buffer;
        error.SetErrorWinApi(GetLastError(), "SwitchToDirectory error to Web at PreparingWebInterface");
        return false;
    }

    //получаем index.html
    if(ReadFileForWebInterface("index.html", buffer, len_buffer, result_read, error) == false){
        delete [] buffer;
        return false;
    }
    
    //Выделяет для std::string html длину прочитанного файла index.html 
    //и произведение кол-ва сенсоров на длину шаблона button_template +
    // + примерное кол-во на добавление имен в шаблон
    main_web_page_components.html.reserve(result_read + sockets.size() * button_template.length() + 400);

    main_web_page_components.html = buffer;
    //вставка контейнеров с кнопками для сенсоров в std::string html содержащая код html
    for(unsigned int i=0;i<sockets.size();i++){
        ready_button = button_template;
        
        ready_button.insert(pos_button_hum, sockets[i].GetName());
        ready_button.insert(pos_button_temp, sockets[i].GetName());
        ready_button.insert(pos_legend, sockets[i].GetName());
        ready_button.insert(pos_id, sockets[i].GetName());
        main_web_page_components.html.insert(main_web_page_components.html.find('{'), ready_button.c_str());
        ready_button.clear();
    }

    //заменяем {{}} в коде html на 4 пробела
    main_web_page_components.html.replace(main_web_page_components.html.find('{'), 4, "    ");

    //получаем style.css
    if(ReadFileForWebInterface("style.css", buffer, len_buffer, result_read, error) == false){
        delete [] buffer;
        return false;
    }
    main_web_page_components.style = buffer;

    //получаем script.js
    if(ReadFileForWebInterface("script.js", buffer, len_buffer, result_read, error) == false){
        delete [] buffer;
        return false;
    }
    main_web_page_components.script = buffer;

    //получаем echarts.common.min.js
    if(ReadFileForWebInterface("echarts.common.min.js", buffer, len_buffer, result_read, error) == false){
        delete [] buffer;
        return false;
    }
    main_web_page_components.echarts = buffer;

    //Возвращаемся в корень проекта
    if(SwitchToDirectory(L"") == false){
        delete [] buffer;
        error.SetErrorWinApi(GetLastError(), "SwitchToDirectory error to root of the project at PreparingWebInterface");
        return false;
    }

    delete [] buffer;
    return true;
}

bool QueryAnalysis(const char *query, int len, std::string &response, std::vector<SensorsInfo>& sockets, PageContent &main_web_page_components, SensorsDB &database, ErrorInfo &error)
{
    //Получаем конец запроса и снимаем квалификатор const
    char * end_request_line = const_cast<char*>(strstr(query,"\r"));
    *end_request_line = '\0';

    if(strstr(query, "/ ") != nullptr){ //index.html
        response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(main_web_page_components.html.length()) + "\r\n\r\n" + main_web_page_components.html + "\r\n";
    }
    else if(strstr(query, "/style.css") != nullptr){
        response = "HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: " + std::to_string(main_web_page_components.style.length()) + "\r\n\r\n" + main_web_page_components.style + "\r\n";
    }
    else if(strstr(query, "/script.js") != nullptr){
        response = "HTTP/1.1 200 OK\r\nContent-Type: text/javascript \r\nContent-Length: " + std::to_string(main_web_page_components.script.length()) + "\r\n\r\n" + main_web_page_components.script + "\r\n";
    }
    else if(strstr(query, "/echarts") != nullptr){
        response = "HTTP/1.1 200 OK\r\nContent-Type: text/javascript \r\nContent-Length: " + std::to_string(main_web_page_components.echarts.length()) + "\r\n\r\n" + main_web_page_components.echarts + "\r\n";
    }
    else if(strstr(query, "/status") != nullptr){ // запрос на определение состояние сенсора активен/не активен
        json status, item;
        bool completion_status = true;
        status["sensors"] = json::array();
        std::string text;

        for(unsigned int i = 0; i < sockets.size(); i++){    
            completion_status = (sockets[i].GetTypeError() == SensorsInfo::TypeError::NO_ERROR_SOCKET ? true : false);
            item["name"] = sockets[i].GetName();
            item["status"] = completion_status;
            status["sensors"].push_back(item);
        }
        text = status.dump();

        response = "HTTP/1.1 200 OK\r\nContent-Type: application/json \r\nContent-Length: " + std::to_string(text.length()) + "\r\n\r\n" + text + "\r\n";        

    }
    else if(strstr(query, "/sensor") != nullptr){//запрос такого типа /sensor?name="x"&type="x"&period="x" ...        
        //Находим начало атрибута name и конец его значения
        char *name = strstr(query, "?name=") + 6; // 6 - длина атрибута(?name=)
        char *end_name = strstr(name, "&");
        std::string sensor_name;
        sensor_name.append(name,end_name - name);
        
        //Находим начало атрибута type и конец его значения
        char *type = strstr(end_name, "type") + 5; // 5 - длина type
        char *end_type = strstr(type, "&");
        std::string type_s;
        type_s.append(type,end_type - type);

        //Находим начало атрибута period и конец его значения
        char *period = strstr(end_type, "=") + 1;
        char *end_period = strstr(period, " ");
        std::string period_s;
        period_s.append(period, end_period - period);

        //Получаем значения по указанному периоду и типу
        std::string text;
        if(type_s == "temperature"){
            if(database.GetTemperature(sensor_name.c_str(), text, period_s) == false){
                error.SetErrorDB(database.GetError());
                return false;
            }
        }
        else
            if(database.GetHumidity(sensor_name.c_str(), text, period_s) == false){
                error.SetErrorDB(database.GetError());
                return false;
            }
        
        
        response = "HTTP/1.1 200 OK\r\nContent-Type: application/json \r\nContent-Length: " + std::to_string(text.length()) + "\r\n\r\n" + text + "\r\n";        
    }
    else if(strstr(query, "/stop")){
        error.SetErrorCustom("Stop server\r\n");
        return false;
    }
    else{
        response = "HTTP/1.1 404 Not Found\r\n\r\n";
    }

    return true;
}

bool OpenSocketListening(SOCKET &socket_listen, ErrorInfo &error)
{
    //открываем сокет
    socket_listen = socket(AF_INET, SOCK_STREAM, 0);
    if(socket_listen == INVALID_SOCKET){
        error.SetErrorSocket(WSAGetLastError());
        return false;
    }
    
    //устанавливаем параметры
    struct sockaddr_in sensor_socket;
    sensor_socket.sin_family = AF_INET;
    sensor_socket.sin_port = htons(atoi("8080"));
    sensor_socket.sin_addr.s_addr = inet_addr("127.0.0.1");

    if(bind(socket_listen, (const sockaddr*)&sensor_socket, sizeof(sensor_socket)) == SOCKET_ERROR){
        error.SetErrorSocket(WSAGetLastError());
        return false;
    };

    if(listen(socket_listen, SOMAXCONN) == SOCKET_ERROR){
        error.SetErrorSocket(WSAGetLastError());
        return false;
    }

    return true;
}

bool HandleEvents(std::vector<SOCKET> &clients, SOCKET socket_listen, std::vector<SensorsInfo> &sockets, fd_set &readfds, PageContent &main_web_page_components, SensorsDB &database, ErrorInfo &error)
{
    constexpr int size_raw_request = 1024;
    char raw_request[size_raw_request];
    int bytes_read, result;
    std::string response;
    
    for(unsigned int i=0; i < clients.size(); i++){
        //Проходимся по клиентам, которые отправили запрос
        if(FD_ISSET(clients[i], &readfds)){
            //получаем запрос
            bytes_read = recv(clients[i], raw_request, size_raw_request - 1, 0);

            //выполняем анализ запроса и оправляем ответ
            if(bytes_read > 0){
                raw_request[bytes_read] = '\0';
                if(QueryAnalysis(raw_request, bytes_read, response, sockets, main_web_page_components, database, error) == false){
                    return false;                    
                }
                result = send(clients[i], response.c_str(), response.length(), 0);
                if(result == SOCKET_ERROR || result == 0){
                    closesocket(clients[i]);
                    //удаляем сокет
                    clients.erase(clients.begin() + i);
                }
            }
            else{ //Корректное завершение или ошибка 
                closesocket(clients[i]);
                //удаляем клиента
                clients.erase(clients.begin() + i);
            }
        }
    }
    
    //Обрабатываем подключение нового клиента
    if(FD_ISSET(socket_listen, &readfds)){
        SOCKET client = accept(socket_listen, nullptr, nullptr);
        if(client == INVALID_SOCKET){
            error.SetErrorSocket(WSAGetLastError());
            return false;
        }
        clients.push_back(client);
    }

    return true;
}

bool CollectSensorData(std::vector<SensorsInfo> &sensors, SensorsDB &database, ErrorInfo &error)
{
    int result, bytes_read;
    constexpr int len_buffer = 1024;
    char buffer[len_buffer];
    const char *name, *temperature,* humidity;

    //работаем только с теми, кто не имел ошибок подключения и 
    for(unsigned int i=0; i < sensors.size(); i++){

        //отправляем данные на сенсоры у которых нет ошибок подключения
        if(sensors[i].GetTypeError() == SensorsInfo::TypeError::NO_ERROR_SOCKET){

            result = send(sensors[i].GetSocket(), sensors[i].Request().c_str(), sensors[i].Request().length(), 0);
            if(result == SOCKET_ERROR){
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::SENDING, WSAGetLastError(), std::time(nullptr));                   
                sensors_mutex.unlock();
                continue;
            }
            else if(result == 0){//корректное завершение сенсора, но это не предусмотрено
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::SENDING, 0, std::time(nullptr));                   
                sensors_mutex.unlock();
                continue;
            }
            
            bytes_read = recv(sensors[i].GetSocket(), buffer, len_buffer - 1, 0);
            if (bytes_read > 0) {
                buffer[bytes_read] = '\0';
            
                AnalyzeRequestBody(buffer, bytes_read, name, temperature, humidity);

                if(database.InsertData(name, temperature, humidity) == false){
                    error.SetErrorDB(database.GetError());
                    return false;
                }
            }
            else if(bytes_read == 0){ //корректное завершение сенсора, но это не предусмотрено
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::RECEIVING, 0, std::time(nullptr));                   
                sensors_mutex.unlock();
                continue;
            }
                else if(bytes_read < 0){ //SOCKET_ERROR
                sensors_mutex.lock();
                    sensors[i].SetError(SensorsInfo::TypeError::RECEIVING, WSAGetLastError(), std::time(nullptr));                   
                sensors_mutex.unlock();    
                continue;
            }
        }
    }

    return true;
    
}

void CompletionWork(WSADATA *WSAData,std::vector<SensorsInfo> &sensors, std::vector<SOCKET> &clients, SOCKET &sock_listen, std::thread &reconnection_thread, std::thread &backupTask_thread, HANDLE hLogFile)
{
    running = false; //устанавливаем условие завершение дочернего потока
    //проверяем работает ли поток, если да, то ожидаем завершения
    if(reconnection_thread.joinable())
        reconnection_thread.join();
    if(backupTask_thread.joinable())
        backupTask_thread.join();
    //Завершаем работу с клиентами
    for(unsigned int i=0; i < clients.size(); i++){
        if(clients.size())
            closesocket(clients[i]);
    }
    //Завершаем работу с сенсорами
    for(unsigned int i=0; i < sensors.size(); i++){
        if(sensors.size())
            closesocket(sensors[i].GetSocket());
    }

    if(sock_listen != INVALID_SOCKET)
        closesocket(sock_listen);
    if(hLogFile != nullptr)
        CloseHandle(hLogFile);
    if(WSAData != nullptr)
        WSACleanup();
    //закрываем дестриптор системного лога
    DeregisterEventSource(hEventLog);

    puts("Shutdown complete");

    std::exit(1);
}


int main(int argc, char** argv)
{
    WSADATA WSAData; // структура для работы с сокетами Windows
    std::vector<SensorsInfo> sensors;
    SensorsDB database;
    HANDLE hLogFile = INVALID_HANDLE_VALUE;
    ErrorInfo error;
    PageContent main_web_page_components;
    int result;
    
    //подготовка к обработке клиентов
    fd_set readfds;
    SOCKET socket_listen = INVALID_SOCKET;
    std::vector<SOCKET> clients;

    //объекты потоков для выгрузки БД и переподключения сенсоров
    std::thread backupTask_thread, reconnection_thread; 
  
    //Устанавливаем функцию-обработчик сигнала консоли
    SetConsoleCtrlHandler(ConsoleHandler, TRUE);


    //Получение путь директории проекта
    if(GetCurrentDirectoryW(MAX_PATH_LEN, path_project) == 0){
        error.SetErrorWinApi(GetLastError(), "GetCurrentDirectoryW");
        error.LogApplicationError(hLogFile, hEventLog); //нет смысла проверять что вернет, так ка програ завершается
        CompletionWork(nullptr, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    //открываем файл логирования
    if(OpenLogFile(hLogFile, error) == false){
        error.LogApplicationError(hLogFile, hEventLog); //нет смысла проверять что вернет, так ка програ завершается
        //здесь можно сразу завершить
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }
    
    //MAKEWORD(2,2) - используется версия WinSock 2.2
    int init_result = WSAStartup(MAKEWORD(2,2), &WSAData);
    if(init_result != 0){
        error.SetErrorCustom("Error WSAStartup");
        error.LogApplicationError(hLogFile, hEventLog);//нет смысла проверять что вернет, так ка програ завершается
        CompletionWork(nullptr, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    //получаем name ip:port сенсоров
    if(LoadSensorsFromFile(sensors, error) == false){
        error.LogApplicationError(hLogFile, hEventLog);//нет смысла проверять что вернет, так ка програ завершается
        CompletionWork(&WSAData,sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    //открываем БД
    if(database.OpenDB() != SQLITE_OK){
        error.SetErrorDB(database.GetError());
        error.LogApplicationError(hLogFile, hEventLog); //нет смысла проверять что вернет, так ка програ завершается
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    if(ConnectingToSensors(sensors, error) == false){
        error.LogApplicationError(hLogFile, hEventLog);
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    ErrorInfo::Result log_status = error.LogSensorConnectionError(sensors, hLogFile, hEventLog);
    AnalizeReturnValueWriteError(log_status, hLogFile, hEventLog, error);


    if(OpenSocketListening(socket_listen, error) == false){
        error.LogApplicationError(hLogFile, hEventLog);
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    if(PreparingWebInterface(sensors, main_web_page_components, error) == false){
        error.LogApplicationError(hLogFile, hEventLog);
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    reconnection_thread = std::thread (ReconnectingToSensors, std::ref(hLogFile), std::ref(sensors), std::ref(error));
    //проверяем запустился ли поток
    if(!reconnection_thread.joinable()){
        error.SetErrorCustom("Failed to create a stream reconnection_thread, resource not captured\r\n");
        error.LogApplicationError(hLogFile, hEventLog);
        CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
    }

    puts("The server is running");
    
    //структура содержащая время, по истечению которого select возвращает управление
    struct timeval timeout;

    auto check_sensors =  std::chrono::steady_clock::now() + std::chrono::seconds(30);
    auto upload_db =  std::chrono::steady_clock::now() + std::chrono::hours(48);

    
    while(true){
        //Проверяем нужно ли закрывать сервер по запросу от пользователя
        if(StopServer){
            CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
        }

        // Устанавливаем всех клиентов и слушающий сокет на прослушивание соединений
        FD_ZERO(&readfds);
        FD_SET(socket_listen, &readfds);
        for(unsigned int i = 0; i < clients.size(); i++){
            FD_SET(clients[i], &readfds);
        }

        //Время ожидания подключений в select 
        timeout.tv_sec = 10;
        timeout.tv_usec = 0;

        result = select(0, &readfds, nullptr, nullptr, &timeout); //timeout не обновляется при выходе

        if(result > 0){ 
            //Обработка результатов select
            if(HandleEvents(clients, socket_listen, sensors, readfds, main_web_page_components, database, error) == false){
                error.LogApplicationError(hLogFile, hEventLog);
                CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
            }
        }
        else if(result < 0){
            error.SetErrorSocket(WSAGetLastError());
            error.LogApplicationError(hLogFile, hEventLog);
            CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
        }
        
        if(std::chrono::steady_clock::now() >= upload_db){
            //наступило время проверить прошло ли заданное кол-во дней записи в БД 
            int number;
            //определяем за сколько дней хранятся данные
            if(database.GetLifetimeDatabase(number) == false){
                error.SetErrorDB(database.GetError());
                error.LogApplicationError(hLogFile, hEventLog);
                CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
            }
            if(number >= 90){ // 90 дней        
                //проверяем, есть ли ресурсы, которые уже отработали и их нужно закрыть
                if(backupTask_thread.joinable())
                    backupTask_thread.join();
                
                    //запускаем поток выгрузки БД
                backupTask_thread = std::thread(&SensorsDB::UploadDatabaseToFile, &database, std::ref(hLogFile), std::ref(hEventLog), std::ref(StopServer), std::ref(error));
                
                //проверяем удалось ли запустить поток
                if(!backupTask_thread.joinable()){
                    error.SetErrorCustom("Failed to create a stream backupTask_thread, resource not captured\r\n");
                    error.LogApplicationError(hLogFile, hEventLog);
                    CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
                }
                
                upload_db = std::chrono::steady_clock::now() + std::chrono::hours(48);
                
            }
        }

        if(std::chrono::steady_clock::now() >= check_sensors){
            if(CollectSensorData(sensors, database, error) == false){
                error.LogApplicationError(hLogFile, hEventLog);
                CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);
            }
            check_sensors =  std::chrono::steady_clock::now() + std::chrono::seconds(30);
        }

        if(running == false)
            break;

    }
        
    
    
      
    
    CompletionWork(&WSAData, sensors, clients, socket_listen, reconnection_thread, backupTask_thread, hLogFile);

    return 0;
}

