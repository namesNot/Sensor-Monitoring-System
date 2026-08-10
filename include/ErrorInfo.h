
#include <mutex>

#include "SensorsInfo.h"

extern const unsigned int MAX_LOG_FILE_SIZE;
std::mutex file_mutex;

class ErrorInfo{
    DWORD errorWinApi, errorSocket;
    std::string additional_error_description;
    std::string errorCustom, errorDB; //errorCustom - пользовательские ошибки
    bool set_errorWinApi, set_errorSocket, set_errorCustom, set_errorDB;

public:
    ErrorInfo(){errorWinApi = errorSocket = 0; set_errorWinApi = set_errorSocket = set_errorCustom = set_errorDB = false;}
    ~ErrorInfo(){}
    enum class Result{FAILED, OK, FILE_SIZE_EXCEEDED};

    inline void SetErrorWinApi(DWORD error_code, std::string text){errorWinApi = error_code; additional_error_description = text; set_errorWinApi = true;} 
    inline void SetErrorSocket(DWORD error_code){errorSocket = error_code; set_errorSocket = true;} 
    inline void SetErrorDB(const char *msg){errorDB = msg; set_errorDB = true;} 
    inline void SetErrorCustom(const char *msg){errorCustom = msg; set_errorCustom = true;}

    void LogApplicationError(HANDLE &hLogFile, HANDLE &hEventLog); // записывает ошибки в лог файл
    Result LogSensorConnectionError(std::vector<SensorsInfo>& sockets, HANDLE &hLogFile, HANDLE &hEventLog); //записывает ошибки сенсоров в лог файл

private:
    std::string GetErrorMessage(DWORD code_error);
    inline std::string GetWinApiErrorMessage(){return GetErrorMessage(errorWinApi);}
    inline std::string GetSocketErrorMessage(){return GetErrorMessage(errorSocket);}
    inline const char* GetDatabaseErrorMessage(){return errorDB.c_str();}
    inline const char* GetCustomErrorMessage(){return errorCustom.c_str();}
};


void ErrorInfo::LogApplicationError(HANDLE &hLogFile, HANDLE &hEventLog)
{
    std::string message;
    bool result = false;

    //определяем тип ошибки и получаем ее текстовое описание
    if(set_errorWinApi){
        message = additional_error_description + " ";
        message += GetWinApiErrorMessage();
        set_errorWinApi = false;
    }
    else if(set_errorSocket){
        message = GetSocketErrorMessage();
        set_errorSocket = false;
    }
    else if(set_errorDB){
        message = GetDatabaseErrorMessage();
        set_errorDB = false;
    }
    else if(set_errorCustom){
        message = GetCustomErrorMessage();
        set_errorCustom = false;
    }

    //Ошибки в прошлых записях нет, значит Пишем в лог файл
    
    if(hLogFile != INVALID_HANDLE_VALUE){
        file_mutex.lock();
        result = WriteFile(hLogFile, message.c_str(), message.length(), NULL, NULL);
        file_mutex.unlock();
        
        //Если ошибка, то пишем в системный лог
        if(result == false){
            //сообщение об ошибке записи в лог файл
            std::string error_file_log = GetErrorMessage(GetLastError());
            //делаем lvalue
            const char *log1 = error_file_log.c_str();
            file_mutex.lock();
                ReportEventA(hEventLog, EVENTLOG_ERROR_TYPE, 0,0,NULL,1,0, &log1, NULL);

            //Сообщение о планируемой ошибке
            //делаем lvalue
                const char *log2 = message.c_str();
                ReportEventA(hEventLog, EVENTLOG_WARNING_TYPE, 0,0,NULL,1,0, &log2, NULL);
            file_mutex.unlock();
            
            return ;
        }   

        if(GetFileSize(hLogFile, NULL) > MAX_LOG_FILE_SIZE){
            return ;
        }
    }
    else {
        //делаем lvalue
        const char *log = message.c_str();
        file_mutex.lock();
            ReportEventA(hEventLog, EVENTLOG_WARNING_TYPE, 0,0,NULL,1,0, &log, NULL);
        file_mutex.unlock();
    }

    return ;
}

ErrorInfo::Result ErrorInfo::LogSensorConnectionError(std::vector<SensorsInfo>& sensors, HANDLE& hLogFile, HANDLE &hEventLog)
{
    std::string message;
    Result result_write = Result::OK;

    for(unsigned int i=0; i < sensors.size(); i++){
        if(sensors[i].GetTypeError() == SensorsInfo::TypeError::NO_ERROR_SOCKET)
            continue;

        //Ошибки в прошлых записях нет, значит Пишем в лог файл
        
        if(hLogFile != INVALID_HANDLE_VALUE){
            file_mutex.lock();
                bool result = WriteFile(hLogFile, sensors[i].GetErrorMessage().c_str(), sensors[i].GetErrorMessage().length(), NULL, NULL);
            file_mutex.unlock();

            //Если ошибка, то пишем в системный лог
            if(result == false){
                hLogFile = INVALID_HANDLE_VALUE;
                //сообщение об ошибке записи в лог файл
                std::string error_file_log = "Error LogSensorConnectionError ";
                error_file_log += GetErrorMessage(GetLastError());
                
                //делаем lvalue
                const char *log1 = error_file_log.c_str();
                file_mutex.lock();
                    ReportEventA(hEventLog, EVENTLOG_ERROR_TYPE, 0,0,NULL,1,0, &log1, NULL);

                //Сообщение о планируемой ошибке
                    message = sensors[i].GetErrorMessage();
                //делаем lvalue
                    const char *log2 = message.c_str();
                    ReportEventA(hEventLog, EVENTLOG_WARNING_TYPE, 0,0,NULL,1,0, &log2, NULL);
                file_mutex.unlock();

                //Дать может быть другое имя, чтобы было указано
                result_write = Result::FAILED;
            }   
            else if(GetFileSize(hLogFile, NULL) > MAX_LOG_FILE_SIZE){
                result_write = Result::FILE_SIZE_EXCEEDED;
            }
        }
        else {
            const char *log1 = message.c_str();
            file_mutex.lock();
                ReportEventA(hEventLog, EVENTLOG_WARNING_TYPE, 0,0,NULL,1,0, &log1, NULL);
            file_mutex.unlock();
        }
    }

    return result_write;
}

std::string ErrorInfo::GetErrorMessage(DWORD code_error)
{
    char *buffer = nullptr;
    DWORD size = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS,
                nullptr,
                code_error,
                0,
                (LPSTR)&buffer,
                0,
                nullptr
    );
    std::string message;
    if(size){
        message = buffer;
        LocalFree(buffer);
    }
    else
        message = "unknown error";

    return message;
}
