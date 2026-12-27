#include "sr_py.h"
#include "heif_image.h"
#include <climits>
#include <cstring>
#include <new>

// Stable-ABI (Py_LIMITED_API >= 0x03080000) bytes-like buffer view helper.
// Zero-copy for immutable `bytes`; for other buffer-protocol objects (bytearray,
// memoryview, numpy.ndarray, QByteArray, etc.), validates via PyMemoryView_FromObject
// and materializes an immutable `bytes` snapshot so the pointer stays safe across
// PyEval_SaveThread() / GIL release.
struct SrPyBytesView
{
    const void* buf = nullptr;
    Py_ssize_t len = 0;
    PyObject* owner = nullptr;

    bool acquire(PyObject* obj)
    {
        release();
        if (!obj)
            return false;
        if (PyBytes_Check(obj))
        {
            char* ptr = nullptr;
            Py_ssize_t n = 0;
            if (PyBytes_AsStringAndSize(obj, &ptr, &n) < 0)
                return false;
            Py_INCREF(obj);
            owner = obj;
            buf = ptr;
            len = n;
            return true;
        }
        PyObject* mv = PyMemoryView_FromObject(obj);
        if (!mv)
            return false;
        PyObject* bytesObj = PyObject_CallMethod(mv, "tobytes", NULL);
        Py_DECREF(mv);
        if (!bytesObj)
            return false;
        char* ptr = nullptr;
        Py_ssize_t n = 0;
        if (PyBytes_AsStringAndSize(bytesObj, &ptr, &n) < 0)
        {
            Py_DECREF(bytesObj);
            return false;
        }
        owner = bytesObj;
        buf = ptr;
        len = n;
        return true;
    }

    void release()
    {
        if (owner)
        {
            Py_DECREF(owner);
            owner = nullptr;
        }
        buf = nullptr;
        len = 0;
    }

    ~SrPyBytesView()
    {
        release();
    }
};

PyMODINIT_FUNC
PyInit_sr_vulkan(void)
{
    return PyModuleDef_Init(&sr_vulkan_module);
}

static PyObject*
sr_py_init(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_init();
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}

static int
sr_py_init_package_path(bool as_default)
{
    PyObject* pyModule = PyImport_ImportModule("sr_vulkan");
    if (!pyModule)
    {
        PyErr_Clear();
        return -1;
    }
    PyObject* v = PyObject_GetAttrString(pyModule, "__file__");
    Py_DECREF(pyModule);
    if (!v)
    {
        PyErr_Clear();
        return -1;
    }

    PyObject* pathModule = PyImport_ImportModule("os.path");
    if (!pathModule)
    {
        Py_DECREF(v);
        PyErr_Clear();
        return -1;
    }
    PyObject* func = PyObject_GetAttrString(pathModule, "dirname");
    Py_DECREF(pathModule);
    if (!func)
    {
        Py_DECREF(v);
        PyErr_Clear();
        return -1;
    }

    PyObject* rel = PyObject_CallFunctionObjArgs(func, v, NULL);
    Py_DECREF(func);
    Py_DECREF(v);
    if (!rel)
    {
        PyErr_Clear();
        return -1;
    }

    int sts = -1;
#if _WIN32
    if (rel != Py_None)
    {
        wchar_t* path = PyUnicode_AsWideCharString(rel, NULL);
        if (!path)
        {
            Py_DECREF(rel);
            PyErr_Clear();
            return -1;
        }
        std::wstring pathCopy(path);
        PyMem_Free(path);
        Py_DECREF(rel);
        PyThreadState* save = PyEval_SaveThread();
        sts = as_default ? sr_init_default_path(pathCopy.c_str()) : sr_init_path(pathCopy.c_str());
        PyEval_RestoreThread(save);
        return sts;
    }
#else
    PyObject* utf8 = PyUnicode_AsUTF8String(rel);
    Py_DECREF(rel);
    if (!utf8)
    {
        PyErr_Clear();
        return -1;
    }
    const char* path = PyBytes_AsString(utf8);
    if (!path)
    {
        Py_DECREF(utf8);
        PyErr_Clear();
        return -1;
    }
    std::string pathCopy(path);
    Py_DECREF(utf8);
    PyThreadState* save = PyEval_SaveThread();
    sts = as_default ? sr_init_default_path(pathCopy.c_str()) : sr_init_path(pathCopy.c_str());
    PyEval_RestoreThread(save);
    return sts;
#endif
    Py_DECREF(rel);
    return sts;
}

static bool
sr_py_parse_back_ids(PyObject* bufobj, std::set<int>& taskIds)
{
    if (!bufobj || PyBytes_Check(bufobj) || PyUnicode_Check(bufobj))
        return false;
    PyObject* iter = PyObject_GetIter(bufobj);
    if (!iter)
    {
        PyErr_Clear();
        return false;
    }
    PyObject* item = NULL;
    while ((item = PyIter_Next(iter)) != NULL)
    {
        long val = PyLong_AsLong(item);
        Py_DECREF(item);
        if (val == -1 && PyErr_Occurred())
        {
            PyErr_Clear();
            Py_DECREF(iter);
            return false;
        }
        taskIds.insert(static_cast<int>(val));
    }
    Py_DECREF(iter);
    if (PyErr_Occurred())
    {
        PyErr_Clear();
        return false;
    }
    return !taskIds.empty();
}

static PyObject*
sr_py_set_thread_num(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init() || sr_is_init_set()) return PyLong_FromLong(-1);
    int  decodeNum = 0;
    int  procNum = 0;
    int  encodeNum = 0;
    char* kwarg_names[] = { (char*)"decodeNum",(char*)"procNum", (char*)"encodeNum", NULL };
    int sts;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "iii", kwarg_names, &decodeNum, &procNum, &encodeNum))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-2);
    }
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_set_thread_num(decodeNum, procNum, encodeNum);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_init_set(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init()) return PyLong_FromLong(-1);
    if (sr_is_init_set()) return PyLong_FromLong(0);
    int  gpuId = 0;
    int  cpuNum = 0;
    int  noSetDefaultPath = 0;
    char* kwarg_names[] = { (char*)"gpuId",(char*)"cpuNum", (char*)"noDefaultPath", NULL };
    int sts;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "i|ii", kwarg_names, &gpuId, &cpuNum, &noSetDefaultPath))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    
    if (!noSetDefaultPath && sr_get_path_size() <= 0)
    {
        if (sr_py_init_package_path(true) < 0)
        {
            sr_set_error("failed to resolve default model path");
            return PyLong_FromLong(-1);
        }
    }
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_init_set(gpuId, cpuNum);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_set_webp_quality(PyObject* self, PyObject* args)
{
    int quality=0;
    if (!PyArg_ParseTuple(args, "i", &quality))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (quality <= 0 || quality > 100)
    {
        sr_set_error("webp quality must be in 1..100");
        return PyLong_FromLong(-1);
    }
    sr_set_webp_quality(quality);
    return PyLong_FromLong(0);
}

static PyObject*
sr_py_set_auto_transform(PyObject* self, PyObject* args)
{
    int flag = 0;
    if (!PyArg_ParseTuple(args, "p", &flag))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    sr_set_auto_transform(flag);
    return PyLong_FromLong(0);
}


static PyObject*
sr_py_set_realcugan_syncgap(PyObject* self, PyObject* args)
{
    int syncgap = 0;
    if (!PyArg_ParseTuple(args, "i", &syncgap))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (syncgap <= 0 || syncgap > 3)
    {
        sr_set_error("realcugan syncgap must be in 1..3");
        return PyLong_FromLong(-1);
    }
    PyThreadState* save = PyEval_SaveThread();
    sr_set_realcugan_syncgap(syncgap);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(0);
}

static PyObject*
sr_py_set_model_cache_size(PyObject* self, PyObject* args, PyObject* kwargs)
{
    int size = 0;
    char* kwarg_names[] = { (char*)"size", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "i", kwarg_names, &size))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (size < 0)
    {
        sr_set_error("model cache size must be >= 0");
        return PyLong_FromLong(-1);
    }
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_set_model_cache_size(size);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_get_model_cache_size(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    return PyLong_FromLong(sr_get_model_cache_size());
}

static PyObject*
sr_py_set_queue_limits(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    int maxTasks = 0;
    long long maxBytes = 0;
    char* kwarg_names[] = { (char*)"maxTasks", (char*)"maxBytes", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|iL", kwarg_names, &maxTasks, &maxBytes))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (maxTasks < 0 || maxBytes < 0)
    {
        sr_set_error("queue limits must be >= 0");
        return PyLong_FromLong(-1);
    }
    int sts = sr_set_queue_limits(maxTasks, static_cast<uint64_t>(maxBytes));
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_get_queue_limits(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    SrQueueLimits limits;
    sr_get_queue_limits(limits);
    return Py_BuildValue(
        "{s:i,s:K,s:i,s:K}",
        "maxTasks", limits.maxTasks,
        "maxBytes", static_cast<unsigned long long>(limits.maxBytes),
        "inflightTasks", limits.inflightTasks,
        "inflightBytes", static_cast<unsigned long long>(limits.inflightBytes)
    );
}

static PyObject*
sr_py_clear(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    if (!sr_is_init_set())
    {
        return PyLong_FromLong(0);
    }
    PyThreadState* save = PyEval_SaveThread();
    sr_clear();
    PyEval_RestoreThread(save);
    return PyLong_FromLong(0);
}


static PyObject*
sr_py_get_error(PyObject* self, PyObject* args)
{
    std::string err = sr_get_error();
    return PyUnicode_FromString(err.c_str());
}

static PyObject*
sr_py_set_debug(PyObject* self, PyObject* args)
{
    unsigned int isDebug;
    if (!PyArg_ParseTuple(args, "i", &isDebug))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    sr_set_debug(bool(isDebug));
    return PyLong_FromLong(0);
}

static PyObject*
sr_py_get_model_name(PyObject* self, PyObject* args)
{
    int modelIndex = 0;
    if (!PyArg_ParseTuple(args, "i", &modelIndex))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }
    std::string name = sr_get_model_name(modelIndex);
    if (name.empty()) {
        char errMsg[512];
        sprintf(errMsg, "[SR_VULKAN] index error, index:%d", modelIndex);
        sr_set_error(errMsg);
        Py_RETURN_NONE;
    }
    return PyUnicode_FromString(name.c_str());
}

static PyObject*
sr_py_get_model_list(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    std::vector<SrModelInfo> models = sr_get_model_list();
    std::map<int, std::string> indexToName;
    for (size_t i = 0; i < models.size(); ++i)
    {
        indexToName[models[i].index] = models[i].name;
    }

    PyObject* pyList = PyList_New(static_cast<Py_ssize_t>(models.size()));
    if (!pyList)
        return NULL;
    for (size_t i = 0; i < models.size(); ++i)
    {
        const SrModelInfo& m = models[i];
        bool isAutoRoute = (!m.heightRules.empty() || m.colorTargetModelIndex > 0 || m.grayTargetModelIndex > 0);
        std::vector<std::string> targets;
        std::set<std::string> seen;
        auto addTarget = [&](int targetIdx) {
            if (targetIdx <= 0)
                return;
            auto it = indexToName.find(targetIdx);
            if (it != indexToName.end() && seen.insert(it->second).second)
            {
                targets.push_back(it->second);
            }
        };
        if (m.colorTargetModelIndex > 0 || m.grayTargetModelIndex > 0)
        {
            addTarget(m.colorTargetModelIndex);
            addTarget(m.grayTargetModelIndex);
        }
        for (size_t r = 0; r < m.heightRules.size(); ++r)
        {
            addTarget(m.heightRules[r].targetModelIndex);
        }

        PyObject* pyTargets = PyList_New(static_cast<Py_ssize_t>(targets.size()));
        if (!pyTargets)
        {
            Py_DECREF(pyList);
            return NULL;
        }
        for (size_t t = 0; t < targets.size(); ++t)
        {
            PyObject* s = PyUnicode_FromString(targets[t].c_str());
            if (!s)
            {
                Py_DECREF(pyTargets);
                Py_DECREF(pyList);
                return NULL;
            }
            PyList_SetItem(pyTargets, static_cast<Py_ssize_t>(t), s);
        }

        PyObject* dict = Py_BuildValue(
            "{s:i,s:i,s:s,s:s,s:s,s:s,s:i,s:i,s:i,s:O,s:O,s:N}",
            "index", m.index,
            "ttaIndex", m.index + 1,
            "name", m.name.c_str(),
            "modelDir", m.modelDir.c_str(),
            "fileName", m.fileName.c_str(),
            "engine", sr_engine_to_string(m.engine),
            "scale", m.scale,
            "noise", m.noise,
            "prepadding", m.prepadding,
            "isBuiltin", m.isBuiltin ? Py_True : Py_False,
            "isAutoRoute", isAutoRoute ? Py_True : Py_False,
            "routeTargets", pyTargets
        );
        if (!dict)
        {
            Py_DECREF(pyList);
            return NULL;
        }
        PyList_SetItem(pyList, static_cast<Py_ssize_t>(i), dict);
    }
    return pyList;
}

static PyObject*
sr_py_register_model(PyObject* self, PyObject* args, PyObject* kwargs)
{
    const char* modelName = NULL;
    const char* modelDir = NULL;
    int scale = 4;
    int prepadding = -1;
    const char* engineStr = "realesrgan";
    int noise = -1;
    const char* fileName = NULL;
    char* kwarg_names[] = {
        (char*)"modelName",
        (char*)"modelDir",
        (char*)"scale",
        (char*)"prepadding",
        (char*)"engine",
        (char*)"noise",
        (char*)"fileName",
        NULL
    };
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "ssi|iziz", kwarg_names,
            &modelName, &modelDir, &scale, &prepadding, &engineStr, &noise, &fileName))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    SrEngine engine = SrEngine::RealESRGAN;
    if (!sr_parse_engine(engineStr, engine))
    {
        sr_set_error("invalid engine, must be waifu2x, realcugan, realsr, or realesrgan");
        return PyLong_FromLong(-1);
    }
    int modelIndex = sr_register_model(modelName, modelDir, scale, prepadding, engine, noise, fileName, false);
    return PyLong_FromLong(modelIndex);
}

static PyObject*
sr_py_unregister_model(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    int modelIndex = 0;
    char* kwarg_names[] = { (char*)"modelIndex", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "i", kwarg_names, &modelIndex))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_unregister_model(modelIndex);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_set_path(PyObject* self, PyObject* args)
{
    int sts = 0;
#if _WIN32
    PyObject* pyModelPathObj = NULL;
    if (!PyArg_ParseTuple(args, "|O", &pyModelPathObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (pyModelPathObj && pyModelPathObj != Py_None)
    {
        wchar_t* modelPath = PyUnicode_AsWideCharString(pyModelPathObj, NULL);
        if (!modelPath)
        {
            PyErr_Clear();
            sr_set_error("invalid path");
            return PyLong_FromLong(-1);
        }
        std::wstring pathCopy(modelPath);
        PyMem_Free(modelPath);
        PyThreadState* save = PyEval_SaveThread();
        sts = sr_init_path(pathCopy.c_str());
        PyEval_RestoreThread(save);
        return PyLong_FromLong(sts);
    }
#else
    const char* modelPath = NULL;
    if (!PyArg_ParseTuple(args, "|z", &modelPath))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    if (modelPath)
    {
        std::string pathCopy(modelPath);
        PyThreadState* save = PyEval_SaveThread();
        sts = sr_init_path(pathCopy.c_str());
        PyEval_RestoreThread(save);
        return PyLong_FromLong(sts);
    }
#endif

    sts = sr_py_init_package_path(false);
    if (sts < 0)
    {
        sr_set_error("failed to resolve default model path");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_remove_wait(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        Py_RETURN_NONE;
    }
    PyObject* bufobj = NULL;
    char * kwarg_names[] = { (char*)"backIds", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O", kwarg_names, &bufobj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    std::set<int> taskIds;
    if (!sr_py_parse_back_ids(bufobj, taskIds))
    {
        sr_set_error("invalid backIds");
        Py_RETURN_NONE;
    }
    PyThreadState* save = PyEval_SaveThread();
    sr_remove_wait(taskIds);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(0);
}

static PyObject*
sr_py_remove(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        Py_RETURN_NONE;
    }
    PyObject* bufobj = NULL;
    char* kwarg_names[] = { (char*)"backIds", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O", kwarg_names, &bufobj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    std::set<int> taskIds;
    if (!sr_py_parse_back_ids(bufobj, taskIds))
    {
        sr_set_error("invalid backIds");
        Py_RETURN_NONE;
    }
    PyThreadState* save = PyEval_SaveThread();
    sr_remove(taskIds);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(0);
}


static bool
sr_parse_optional_quality(PyObject* obj, int& outQualityOverride)
{
    outQualityOverride = -1;
    if (!obj || obj == Py_None)
        return true;
    if (PyBool_Check(obj) || !PyLong_Check(obj))
        return false;
    int overflow = 0;
    long long val = PyLong_AsLongLongAndOverflow(obj, &overflow);
    if (PyErr_Occurred())
    {
        PyErr_Clear();
        return false;
    }
    if (overflow != 0 || val < 1 || val > 100)
    {
        outQualityOverride = 0;
        return true;
    }
    outQualityOverride = static_cast<int>(val);
    return true;
}

static PyObject*
sr_py_add(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        sr_set_error("sr_vulkan not init");
        return PyLong_FromLong(-1);
    }
    SrPyBytesView view;
    PyObject* dataObj = NULL;
    int sts = 1;
    int callBack = 0;
    int modelIndex = 0;
    const char* format = NULL;
    int width = 0;
    int high = 0;
    int tileSize = 0;
    float scale = 0.0f;
    PyObject* qualityObj = Py_None;

    char* kwarg_names[] = { (char*)"data",(char*)"modelIndex",(char*)"backId",(char*)"scale", (char*)"format", (char *)"tileSize", (char*)"quality", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oiif|siO", kwarg_names, &dataObj, &modelIndex, &callBack, &scale, &format, &tileSize, &qualityObj))
    {
        PyErr_Clear();
        dataObj = NULL;
        modelIndex = 0;
        callBack = 0;
        scale = 0.0f;
        width = 0;
        high = 0;
        format = NULL;
        tileSize = 0;
        qualityObj = Py_None;
        char* kwarg_names2[] = { (char*)"data",(char*)"modelIndex",(char*)"backId", (char*)"width", (char*)"height",(char*)"format", (char*)"tileSize", (char*)"quality", NULL};
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oiiii|siO", kwarg_names2, &dataObj, &modelIndex, &callBack, &width, &high, &format, &tileSize, &qualityObj))
        {
            PyErr_Clear();
            sr_set_error("invalid params");
            return PyLong_FromLong(-2);
        }
        scale = 0.0f;
    }

    if (!view.acquire(dataObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-2);
    }

    int qualityOverride = -1;
    if (!sr_parse_optional_quality(qualityObj, qualityOverride))
    {
        view.release();
        sr_set_error("invalid quality");
        return PyLong_FromLong(-2);
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        sr_set_error("invalid data");
        return PyLong_FromLong(-3);
    }

    const size_t dataSize = static_cast<size_t>(view.len);
    unsigned char* data = (unsigned char*)malloc(dataSize);
    if (!data)
    {
        view.release();
        sr_set_error("out of memory");
        return PyLong_FromLong(-3);
    }
    memcpy(data, view.buf, dataSize);
    std::string fmtCopy(format ? format : "");
    view.release();

    PyThreadState* save;
    save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sts = sr_addData(
            data,
            static_cast<unsigned int>(dataSize),
            callBack,
            modelIndex,
            fmtCopy.empty() ? NULL : fmtCopy.c_str(),
            static_cast<unsigned long>(width > 0 ? width : 0),
            static_cast<unsigned long>(high > 0 ? high : 0),
            scale,
            tileSize,
            qualityOverride
        );
    }
    catch (const std::bad_alloc&)
    {
        sr_set_error("out of memory");
        sts = -3;
    }
    catch (...)
    {
        sr_set_error("internal error");
        sts = -3;
    }
#else
    sts = sr_addData(
        data,
        static_cast<unsigned int>(dataSize),
        callBack,
        modelIndex,
        fmtCopy.empty() ? NULL : fmtCopy.c_str(),
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(high > 0 ? high : 0),
        scale,
        tileSize,
        qualityOverride
    );
#endif
    PyEval_RestoreThread(save);

    return PyLong_FromLong(sts);
}

static PyObject*
sr_build_task_result_dict(const SrTaskResult& result, bool include_channels)
{
    if (result.outSize > static_cast<size_t>(PY_SSIZE_T_MAX))
    {
        PyErr_NoMemory();
        return NULL;
    }
    PyObject* dict = NULL;
    if (include_channels)
    {
        dict = Py_BuildValue(
            "{s:y#,s:s,s:s,s:i,s:i,s:i,s:i,s:i,s:i,s:i,s:i,s:O,s:i,s:d,s:d,s:d,s:d,s:s,s:s}",
            "data", (char*)result.out, (Py_ssize_t)result.outSize,
            "format", result.format.c_str(),
            "inFormat", result.inFormat.c_str(),
            "inWidth", result.inWidth,
            "inHeight", result.inHeight,
            "outWidth", result.outWidth,
            "outHeight", result.outHeight,
            "bitDepth", result.bitDepth,
            "channels", result.channels,
            "modelIndex", result.modelIndex,
            "requestedModelIndex", result.requestedModelIndex,
            "isAnimated", result.isAnimated ? Py_True : Py_False,
            "backId", result.callBack,
            "tick", result.tick,
            "decodeTick", result.decodeTick,
            "procTick", result.procTick,
            "encodeTick", result.encodeTick,
            "error", result.err.c_str(),
            "errorCode", result.errorCode.c_str()
        );
    }
    else
    {
        dict = Py_BuildValue(
            "{s:y#,s:s,s:s,s:i,s:i,s:i,s:i,s:i,s:i,s:i,s:O,s:i,s:d,s:d,s:d,s:d,s:s,s:s}",
            "data", (char*)result.out, (Py_ssize_t)result.outSize,
            "format", result.format.c_str(),
            "inFormat", result.inFormat.c_str(),
            "inWidth", result.inWidth,
            "inHeight", result.inHeight,
            "outWidth", result.outWidth,
            "outHeight", result.outHeight,
            "bitDepth", result.bitDepth,
            "modelIndex", result.modelIndex,
            "requestedModelIndex", result.requestedModelIndex,
            "isAnimated", result.isAnimated ? Py_True : Py_False,
            "backId", result.callBack,
            "tick", result.tick,
            "decodeTick", result.decodeTick,
            "procTick", result.procTick,
            "encodeTick", result.encodeTick,
            "error", result.err.c_str(),
            "errorCode", result.errorCode.c_str()
        );
    }
    return dict;
}

static PyObject*
sr_build_decode_raw_dict(const SrDecodeRawResult& result)
{
    if (result.dataSize > static_cast<size_t>(PY_SSIZE_T_MAX))
    {
        PyErr_NoMemory();
        return NULL;
    }
    const char* rawPtr = (result.data && result.dataSize > 0) ? static_cast<const char*>(result.data) : NULL;
    const Py_ssize_t rawLen = rawPtr ? static_cast<Py_ssize_t>(result.dataSize) : 0;

    return Py_BuildValue(
        "{s:y#,s:i,s:i,s:i,s:s,s:i,s:i,s:i,s:i,s:O,s:s,s:O,s:s,s:s}",
        "data", rawPtr, rawLen,
        "width", result.width,
        "height", result.height,
        "channels", result.channels,
        "pixelFormat", result.pixelFormat.c_str(),
        "origWidth", result.origWidth,
        "origHeight", result.origHeight,
        "bitDepth", result.bitDepth,
        "outBitDepth", result.outBitDepth,
        "hasAlpha", result.hasAlpha ? Py_True : Py_False,
        "format", result.format.c_str(),
        "isAnimated", result.isAnimated ? Py_True : Py_False,
        "error", result.err.c_str(),
        "errorCode", result.errorCode.c_str()
    );
}

static PyObject*
sr_build_probe_dict(const SrProbeResult& result)
{
    return Py_BuildValue(
        "{s:s,s:i,s:i,s:i,s:i,s:O,s:i,s:O,s:i,s:i,s:i,s:s,s:s}",
        "format", result.format.c_str(),
        "width", result.width,
        "height", result.height,
        "origWidth", result.origWidth,
        "origHeight", result.origHeight,
        "isAnimated", result.isAnimated ? Py_True : Py_False,
        "frameCount", result.frameCount,
        "hasAlpha", result.hasAlpha ? Py_True : Py_False,
        "bitDepth", result.bitDepth,
        "loopCount", result.loopCount,
        "orientation", result.orientation,
        "error", result.err.c_str(),
        "errorCode", result.errorCode.c_str()
    );
}

static PyObject*
sr_py_process(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE;
    }

    SrPyBytesView view;
    PyObject* dataObj = NULL;
    int modelIndex = 0;
    const char* format = NULL;
    int width = 0;
    int height = 0;
    int tileSize = 0;
    float scale = 0.0f;
    PyObject* qualityObj = Py_None;

    char* kwarg_names[] = { (char*)"data", (char*)"modelIndex", (char*)"scale", (char*)"format", (char*)"tileSize", (char*)"quality", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oif|siO", kwarg_names, &dataObj, &modelIndex, &scale, &format, &tileSize, &qualityObj))
    {
        PyErr_Clear();
        dataObj = NULL;
        modelIndex = 0;
        scale = 0.0f;
        width = 0;
        height = 0;
        format = NULL;
        tileSize = 0;
        qualityObj = Py_None;
        char* kwarg_names2[] = { (char*)"data", (char*)"modelIndex", (char*)"width", (char*)"height", (char*)"format", (char*)"tileSize", (char*)"quality", NULL };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oiii|siO", kwarg_names2, &dataObj, &modelIndex, &width, &height, &format, &tileSize, &qualityObj))
        {
            PyErr_Clear();
            sr_set_error("invalid params");
            Py_RETURN_NONE;
        }
        scale = 0.0f;
    }

    if (!view.acquire(dataObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    int qualityOverride = -1;
    if (!sr_parse_optional_quality(qualityObj, qualityOverride))
    {
        view.release();
        sr_set_error("invalid quality");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sts = sr_process(
            static_cast<const unsigned char*>(view.buf),
            static_cast<unsigned int>(view.len),
            modelIndex,
            format,
            static_cast<unsigned long>(width > 0 ? width : 0),
            static_cast<unsigned long>(height > 0 ? height : 0),
            scale,
            tileSize,
            result,
            qualityOverride
        );
    }
    catch (const std::bad_alloc&)
    {
        if (result.out) { free(result.out); result.out = NULL; }
        result.outSize = 0;
        result.err = "out of memory";
        result.errorCode = "oom";
        sr_set_error("out of memory");
        sts = 1;
    }
    catch (...)
    {
        if (result.out) { free(result.out); result.out = NULL; }
        result.outSize = 0;
        result.err = "internal error";
        result.errorCode = "internal_error";
        sr_set_error("internal error");
        sts = 1;
    }
#else
    sts = sr_process(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        modelIndex,
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(height > 0 ? height : 0),
        scale,
        tileSize,
        result,
        qualityOverride
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    if (sts <= 0)
    {
        if (result.out) free(result.out);
        Py_RETURN_NONE;
    }

    PyObject* dict = sr_build_task_result_dict(result, false);
    if (result.out) free(result.out);
    return dict;
}

static PyObject*
sr_py_process_raw(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE;
    }

    SrPyBytesView view;
    PyObject* dataObj = NULL;
    int width = 0;
    int height = 0;
    int channels = 0;
    int modelIndex = 0;
    float scale = 0.0f;
    int outWidth = 0;
    int outHeight = 0;
    int bitDepth = 8;
    int tileSize = 0;

    char* kwarg_names[] = {
        (char*)"data", (char*)"width", (char*)"height", (char*)"channels",
        (char*)"modelIndex", (char*)"scale", (char*)"outWidth", (char*)"outHeight",
        (char*)"bitDepth", (char*)"tileSize", NULL
    };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oiiii|fiiii", kwarg_names,
        &dataObj, &width, &height, &channels, &modelIndex, &scale, &outWidth, &outHeight, &bitDepth, &tileSize)
        || !view.acquire(dataObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0)
    {
        view.release();
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sts = sr_process_raw(
            static_cast<const unsigned char*>(view.buf),
            static_cast<size_t>(view.len),
            width,
            height,
            channels,
            bitDepth,
            modelIndex,
            static_cast<unsigned long>(outWidth > 0 ? outWidth : 0),
            static_cast<unsigned long>(outHeight > 0 ? outHeight : 0),
            scale,
            tileSize,
            result
        );
    }
    catch (const std::bad_alloc&)
    {
        if (result.out) { free(result.out); result.out = NULL; }
        result.outSize = 0;
        result.err = "out of memory";
        result.errorCode = "oom";
        sr_set_error("out of memory");
        sts = 1;
    }
    catch (...)
    {
        if (result.out) { free(result.out); result.out = NULL; }
        result.outSize = 0;
        result.err = "internal error";
        result.errorCode = "internal_error";
        sr_set_error("internal error");
        sts = 1;
    }
#else
    sts = sr_process_raw(
        static_cast<const unsigned char*>(view.buf),
        static_cast<size_t>(view.len),
        width,
        height,
        channels,
        bitDepth,
        modelIndex,
        static_cast<unsigned long>(outWidth > 0 ? outWidth : 0),
        static_cast<unsigned long>(outHeight > 0 ? outHeight : 0),
        scale,
        tileSize,
        result
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    if (sts <= 0)
    {
        if (result.out) free(result.out);
        Py_RETURN_NONE;
    }

    PyObject* dict = sr_build_task_result_dict(result, true);
    if (result.out) free(result.out);
    return dict;
}

static PyObject*
sr_py_convert(PyObject* self, PyObject* args, PyObject* kwargs)
{
    SrPyBytesView view;
    PyObject* dataObj = NULL;
    const char* format = "";
    int width = 0;
    int height = 0;
    PyObject* autoTransformObj = Py_None;
    PyObject* qualityObj = Py_None;

    char* kwarg_names[] = { (char*)"data", (char*)"format", (char*)"width", (char*)"height", (char*)"autoTransform", (char*)"quality", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|ziiOO", kwarg_names, &dataObj, &format, &width, &height, &autoTransformObj, &qualityObj)
        || !view.acquire(dataObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    int autoTransformOverride = -1;
    if (autoTransformObj && autoTransformObj != Py_None)
    {
        int truth = PyObject_IsTrue(autoTransformObj);
        if (truth < 0)
        {
            view.release();
            PyErr_Clear();
            sr_set_error("invalid autoTransform");
            Py_RETURN_NONE;
        }
        autoTransformOverride = truth ? 1 : 0;
    }

    int qualityOverride = -1;
    if (!sr_parse_optional_quality(qualityObj, qualityOverride))
    {
        view.release();
        sr_set_error("invalid quality");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sts = sr_convert(
            static_cast<const unsigned char*>(view.buf),
            static_cast<unsigned int>(view.len),
            format,
            static_cast<unsigned long>(width > 0 ? width : 0),
            static_cast<unsigned long>(height > 0 ? height : 0),
            result,
            autoTransformOverride,
            qualityOverride
        );
    }
    catch (const std::bad_alloc&)
    {
        result.isSuc = false;
        result.err = "out of memory";
        result.errorCode = "oom";
        sts = 1;
    }
    catch (...)
    {
        result.isSuc = false;
        result.err = "unexpected internal error";
        result.errorCode = "io_error";
        sts = 1;
    }
#else
    sts = sr_convert(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(height > 0 ? height : 0),
        result,
        autoTransformOverride,
        qualityOverride
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    if (sts <= 0)
    {
        if (result.out) free(result.out);
        Py_RETURN_NONE;
    }

    PyObject* dict = sr_build_task_result_dict(result, false);
    if (result.out) free(result.out);
    return dict;
}

static PyObject*
sr_py_convert_slices(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    SrPyBytesView view;
    PyObject* dataObj = NULL;
    PyObject* slicesObj = NULL;
    const char* format = "";
    int width = 0;
    int height = 0;
    PyObject* autoTransformObj = NULL;
    const char* axis = "y";
    PyObject* qualityObj = Py_None;

    char* kwarg_names[] = { (char*)"data", (char*)"slices", (char*)"format", (char*)"width", (char*)"height", (char*)"autoTransform", (char*)"axis", (char*)"quality", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|ziiOzO", kwarg_names, &dataObj, &slicesObj, &format, &width, &height, &autoTransformObj, &axis, &qualityObj)
        || !view.acquire(dataObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    int autoTransformOverride = 0; // Default False to match PIL Image.open raw pixel order
    if (autoTransformObj == Py_None)
    {
        autoTransformOverride = -1;
    }
    else if (autoTransformObj != NULL)
    {
        int truth = PyObject_IsTrue(autoTransformObj);
        if (truth < 0)
        {
            view.release();
            PyErr_Clear();
            sr_set_error("invalid autoTransform");
            Py_RETURN_NONE;
        }
        autoTransformOverride = truth ? 1 : 0;
    }

    int qualityOverride = -1;
    if (!sr_parse_optional_quality(qualityObj, qualityOverride))
    {
        view.release();
        sr_set_error("invalid quality");
        Py_RETURN_NONE;
    }

    std::vector<int> order;
    int reverseNum = 0;
    if (!slicesObj || PyBool_Check(slicesObj) || PyUnicode_Check(slicesObj) || PyBytes_Check(slicesObj) || PyByteArray_Check(slicesObj))
    {
        view.release();
        sr_set_error("invalid slices");
        Py_RETURN_NONE;
    }
    if (PyLong_Check(slicesObj))
    {
        int overflow = 0;
        long long val = PyLong_AsLongLongAndOverflow(slicesObj, &overflow);
        if (PyErr_Occurred() || overflow != 0 || val < INT_MIN || val > INT_MAX)
        {
            view.release();
            PyErr_Clear();
            sr_set_error("invalid slices");
            Py_RETURN_NONE;
        }
        reverseNum = static_cast<int>(val);
    }
    else
    {
        // PySequence_Tuple produces an immutable tuple snapshot (thread-safe on free-threaded CPython
        // even when slicesObj is a shared mutable list).
        PyObject* seq = PySequence_Tuple(slicesObj);
        if (!seq)
        {
            view.release();
            PyErr_Clear();
            sr_set_error("invalid slices");
            Py_RETURN_NONE;
        }
        const Py_ssize_t len = PyTuple_Size(seq);
        if (len < 0 || static_cast<uint64_t>(len) > SR_MAX_DECODE_DIM)
        {
            Py_DECREF(seq);
            view.release();
            sr_set_error("invalid slices");
            Py_RETURN_NONE;
        }
#if SR_HAS_EXCEPTIONS
        try
        {
            order.reserve(static_cast<size_t>(len));
        }
        catch (const std::bad_alloc&)
        {
            Py_DECREF(seq);
            view.release();
            PyErr_NoMemory();
            return NULL;
        }
#else
        order.reserve(static_cast<size_t>(len));
#endif
        for (Py_ssize_t i = 0; i < len; ++i)
        {
            PyObject* item = PyTuple_GetItem(seq, i);
            if (PyBool_Check(item) || !PyLong_Check(item))
            {
                Py_DECREF(seq);
                view.release();
                sr_set_error("invalid slices");
                Py_RETURN_NONE;
            }
            int overflow = 0;
            long long val = PyLong_AsLongLongAndOverflow(item, &overflow);
            if (PyErr_Occurred() || overflow != 0 || val < INT_MIN || val > INT_MAX)
            {
                Py_DECREF(seq);
                view.release();
                PyErr_Clear();
                sr_set_error("invalid slices");
                Py_RETURN_NONE;
            }
            order.push_back(static_cast<int>(val));
        }
        Py_DECREF(seq);
    }

    SrTaskResult result;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sts = sr_convert_slices(
            static_cast<const unsigned char*>(view.buf),
            static_cast<unsigned int>(view.len),
            order,
            reverseNum,
            axis,
            format,
            static_cast<unsigned long>(width > 0 ? width : 0),
            static_cast<unsigned long>(height > 0 ? height : 0),
            result,
            autoTransformOverride,
            qualityOverride
        );
    }
    catch (const std::bad_alloc&)
    {
        result.isSuc = false;
        result.err = "out of memory";
        result.errorCode = "oom";
        sts = 1;
    }
    catch (...)
    {
        result.isSuc = false;
        result.err = "unexpected internal error";
        result.errorCode = "io_error";
        sts = 1;
    }
#else
    sts = sr_convert_slices(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        order,
        reverseNum,
        axis,
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(height > 0 ? height : 0),
        result,
        autoTransformOverride,
        qualityOverride
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    if (sts <= 0)
    {
        if (result.out) free(result.out);
        Py_RETURN_NONE;
    }

    PyObject* dict = sr_build_task_result_dict(result, false);
    if (result.out) free(result.out);
    return dict;
}

static PyObject*
sr_py_decode_raw(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    SrPyBytesView view;
    PyObject* dataObj = NULL;
    int maxEdge = 0;
    PyObject* autoTransformObj = Py_None;
    int maxWidth = 0;
    int maxHeight = 0;
    const char* pixelFormat = "auto";
    int bitDepth = 8;

    char* kwarg_names[] = {
        (char*)"data", (char*)"maxEdge", (char*)"autoTransform",
        (char*)"maxWidth", (char*)"maxHeight", (char*)"pixelFormat",
        (char*)"bitDepth", NULL
    };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|iOiisi", kwarg_names,
        &dataObj, &maxEdge, &autoTransformObj, &maxWidth, &maxHeight, &pixelFormat, &bitDepth)
        || !view.acquire(dataObj))
    {
        PyErr_Clear();
        SrDecodeRawResult errRes;
        errRes.err = "invalid params";
        errRes.errorCode = "invalid_arg";
        sr_set_error(errRes.err.c_str());
        return sr_build_decode_raw_dict(errRes);
    }

    int autoTransformOverride = -1;
    if (autoTransformObj && autoTransformObj != Py_None)
    {
        int truth = PyObject_IsTrue(autoTransformObj);
        if (truth < 0)
        {
            view.release();
            PyErr_Clear();
            SrDecodeRawResult errRes;
            errRes.err = "invalid autoTransform";
            errRes.errorCode = "invalid_arg";
            sr_set_error(errRes.err.c_str());
            return sr_build_decode_raw_dict(errRes);
        }
        autoTransformOverride = truth ? 1 : 0;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        SrDecodeRawResult errRes;
        errRes.err = "invalid data";
        errRes.errorCode = "invalid_arg";
        sr_set_error(errRes.err.c_str());
        return sr_build_decode_raw_dict(errRes);
    }

    SrDecodeRawResult result;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sr_decode_raw(
            static_cast<const unsigned char*>(view.buf),
            static_cast<unsigned int>(view.len),
            maxEdge,
            autoTransformOverride,
            result,
            maxWidth,
            maxHeight,
            pixelFormat,
            bitDepth
        );
    }
    catch (const std::bad_alloc&)
    {
        result.err = "out of memory";
        result.errorCode = "oom";
        result.isSuc = false;
    }
    catch (...)
    {
        result.err = "unexpected internal error";
        result.errorCode = "io_error";
        result.isSuc = false;
    }
#else
    sr_decode_raw(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        maxEdge,
        autoTransformOverride,
        result,
        maxWidth,
        maxHeight,
        pixelFormat,
        bitDepth
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    PyObject* dict = sr_build_decode_raw_dict(result);
    if (result.data) free(result.data);
    return dict;
}

static PyObject*
sr_py_probe(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    SrPyBytesView view;
    PyObject* dataObj = NULL;
    PyObject* autoTransformObj = Py_None;

    char* kwarg_names[] = { (char*)"data", (char*)"autoTransform", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|O", kwarg_names, &dataObj, &autoTransformObj)
        || !view.acquire(dataObj))
    {
        PyErr_Clear();
        SrProbeResult errRes;
        errRes.err = "invalid params";
        errRes.errorCode = "invalid_arg";
        sr_set_error(errRes.err.c_str());
        return sr_build_probe_dict(errRes);
    }

    int autoTransformOverride = -1;
    if (autoTransformObj && autoTransformObj != Py_None)
    {
        int truth = PyObject_IsTrue(autoTransformObj);
        if (truth < 0)
        {
            view.release();
            PyErr_Clear();
            SrProbeResult errRes;
            errRes.err = "invalid autoTransform";
            errRes.errorCode = "invalid_arg";
            sr_set_error(errRes.err.c_str());
            return sr_build_probe_dict(errRes);
        }
        autoTransformOverride = truth ? 1 : 0;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        view.release();
        SrProbeResult errRes;
        errRes.err = "invalid data";
        errRes.errorCode = "invalid_arg";
        sr_set_error(errRes.err.c_str());
        return sr_build_probe_dict(errRes);
    }

    SrProbeResult result;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        sr_probe(
            static_cast<const unsigned char*>(view.buf),
            static_cast<unsigned int>(view.len),
            autoTransformOverride,
            result
        );
    }
    catch (const std::bad_alloc&)
    {
        result.err = "out of memory";
        result.errorCode = "oom";
        result.isSuc = false;
    }
    catch (...)
    {
        result.err = "unexpected internal error";
        result.errorCode = "io_error";
        result.isSuc = false;
    }
#else
    sr_probe(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        autoTransformOverride,
        result
    );
#endif
    PyEval_RestoreThread(save);
    view.release();

    return sr_build_probe_dict(result);
}

static PyObject*
sr_py_set_avif_quality(PyObject* self, PyObject* args)
{
    (void)self;
    int quality = 75;
    if (!PyArg_ParseTuple(args, "i", &quality))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sr_set_avif_quality(quality));
}

static PyObject*
sr_py_set_avif_speed(PyObject* self, PyObject* args)
{
    (void)self;
    int speed = 6;
    if (!PyArg_ParseTuple(args, "i", &speed))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sr_set_avif_speed(speed));
}

static PyObject*
sr_py_set_jpeg_quality(PyObject* self, PyObject* args)
{
    (void)self;
    int quality = 85;
    if (!PyArg_ParseTuple(args, "i", &quality))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sr_set_jpeg_quality(quality));
}

static PyObject*
sr_py_set_jxl_quality(PyObject* self, PyObject* args)
{
    (void)self;
    int quality = 90;
    if (!PyArg_ParseTuple(args, "i", &quality))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sr_set_jxl_quality(quality));
}

static PyObject*
sr_py_set_gif_quality(PyObject* self, PyObject* args)
{
    (void)self;
    int quality = 90;
    if (!PyArg_ParseTuple(args, "i", &quality))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    return PyLong_FromLong(sr_set_gif_quality(quality));
}

static PyObject*
sr_py_set_max_decode_pixels(PyObject* self, PyObject* args)
{
    (void)self;
    long long maxPixels = 0;
    if (!PyArg_ParseTuple(args, "L", &maxPixels) || maxPixels < 0)
    {
        PyErr_Clear();
        sr_set_error("invalid maxPixels");
        return PyLong_FromLong(-1);
    }
    int sts = sr_set_max_decode_pixels(static_cast<uint64_t>(maxPixels));
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_register_heif_library(PyObject* self, PyObject* args)
{
    (void)self;
    const char* path = NULL;
    if (!PyArg_ParseTuple(args, "s", &path))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_FALSE;
    }
    std::string libPath = path ? path : "";
    std::string err;
    bool ok = false;
    PyThreadState* save = PyEval_SaveThread();
    ok = sr_register_heif_library(libPath.c_str(), err);
    PyEval_RestoreThread(save);
    if (!ok)
    {
        sr_set_error(err.empty() ? "failed to load libheif library" : err.c_str());
        Py_RETURN_FALSE;
    }
    Py_RETURN_TRUE;
}

static PyObject*
sr_py_has_heif_plugin(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    bool avail = false;
    PyThreadState* save = PyEval_SaveThread();
    avail = sr_has_heif_plugin();
    PyEval_RestoreThread(save);
    return PyBool_FromLong(avail ? 1 : 0);
}

static PyObject*
sr_py_get_heif_version(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    std::string ver;
    PyThreadState* save = PyEval_SaveThread();
    ver = sr_get_heif_version();
    PyEval_RestoreThread(save);
    return PyUnicode_DecodeUTF8(ver.c_str(), static_cast<Py_ssize_t>(ver.size()), "replace");
}

static PyObject*
sr_py_get_info(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    std::vector<std::string> gpuNames;
    int sts = 0;
    PyThreadState* save = PyEval_SaveThread();
    sts = sr_get_gpu_info(gpuNames);
    PyEval_RestoreThread(save);
    if (sts < 0)
    {
        Py_RETURN_NONE;
    }
    PyObject* pyList = PyList_New(static_cast<Py_ssize_t>(gpuNames.size()));
    if (!pyList)
        return NULL;
    for (size_t i = 0; i < gpuNames.size(); i++)
    {
        PyObject* item = PyUnicode_DecodeUTF8(gpuNames[i].c_str(), static_cast<Py_ssize_t>(gpuNames[i].size()), "replace");
        if (!item)
        {
            Py_DECREF(pyList);
            return NULL;
        }
        PyList_SetItem(pyList, static_cast<Py_ssize_t>(i), item);
    }
    return pyList;
}


static PyObject*
sr_py_get_gpu_core(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    int gpuId = 0;
    char* kwarg_names[] = { (char*)"gpuId", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|i", kwarg_names, &gpuId))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    int gpu_queue_count = 0;
    PyThreadState* save = PyEval_SaveThread();
    gpu_queue_count = sr_get_gpu_core_num(gpuId);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(gpu_queue_count);
}

static PyObject*
sr_py_get_cpu_core(PyObject* self, PyObject* args)
{
    (void)self;
    (void)args;
    int cpu_queue_count = 0;
    PyThreadState* save = PyEval_SaveThread();
    cpu_queue_count = sr_get_cpu_core_num();
    PyEval_RestoreThread(save);
    return PyLong_FromLong(cpu_queue_count);
}


// Deprecated: legacy tuple-returning interface; use sr_py_load2() instead.
static PyObject*
sr_py_load(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set()) 
    { 
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE; 
    }
    void* out = NULL;
    unsigned long outSize = 0;
    int block = 0;
    double tick = 0;
    int callBack;
    char* kwarg_names[] = { (char*)"block", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|i", kwarg_names, &block))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }
    PyThreadState* save;
    save = PyEval_SaveThread();
    char format[16] = "";

    int sts = sr_getData(out, outSize, tick, callBack, format, block);
    PyEval_RestoreThread(save);
    if (sts <= 0)
    {
        Py_RETURN_NONE;
    }
    PyObject* data = Py_BuildValue("y#sid", (char*)out, (Py_ssize_t)outSize, format, callBack, tick);
    if (out) free(out);
    return data;
}

static PyObject*
sr_py_load2(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!sr_is_init_set())
    {
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE;
    }
    int block = 0;
    char* kwarg_names[] = { (char*)"block", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|i", kwarg_names, &block))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    PyThreadState* save;
    save = PyEval_SaveThread();
    int sts = sr_getData2(result, block);
    PyEval_RestoreThread(save);
    if (sts <= 0)
    {
        Py_RETURN_NONE;
    }

    PyObject* dict = sr_build_task_result_dict(result, false);
    if (result.out) free(result.out);
    return dict;
}

static PyObject*
sr_py_stop(PyObject* self, PyObject* args, PyObject* kwargs)
{
    (void)self;
    int waitFlag = 0;
    char* kwarg_names[] = { (char*)"wait", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|p", kwarg_names, &waitFlag))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        return PyLong_FromLong(-1);
    }
    PyThreadState* save = PyEval_SaveThread();
    int sts = sr_stop(waitFlag != 0);
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}


static PyObject*
sr_py_version(PyObject* self, PyObject* args)
{
    PyObject* data = Py_BuildValue("s", Version);
    return data;
}

// ---------------------------------------------------------------------------
// Python C-API Extension Type: sr_vulkan.AnimDecoder
// ---------------------------------------------------------------------------
typedef struct
{
    PyObject_HEAD
    SrAnimDecoder* impl;
} PySrAnimDecoderObject;

static PyObject*
sr_anim_py_new(PyTypeObject* type, PyObject* args, PyObject* kwargs)
{
    (void)args;
    (void)kwargs;
    allocfunc alloc_fn = reinterpret_cast<allocfunc>(PyType_GetSlot(type, Py_tp_alloc));
    PySrAnimDecoderObject* self = reinterpret_cast<PySrAnimDecoderObject*>(alloc_fn(type, 0));
    if (!self)
        return NULL;
    // Allocate impl once in tp_new and destroy only in tp_dealloc so self->impl pointer is
    // immutable across the object lifetime (eliminates tp_init re-entry UAF & 3.13t data races).
    self->impl = new (std::nothrow) SrAnimDecoder();
    if (!self->impl)
    {
        Py_DECREF(self);
        return PyErr_NoMemory();
    }
    return reinterpret_cast<PyObject*>(self);
}

static void
sr_anim_py_dealloc(PySrAnimDecoderObject* self)
{
    SrAnimDecoder* impl = self->impl;
    self->impl = NULL;
    if (impl)
    {
        PyThreadState* save = PyEval_SaveThread();
        delete impl;
        PyEval_RestoreThread(save);
    }
    PyTypeObject* tp = Py_TYPE(self);
    freefunc free_fn = reinterpret_cast<freefunc>(PyType_GetSlot(tp, Py_tp_free));
    free_fn(reinterpret_cast<PyObject*>(self));
    // Heap types created via PyType_FromSpec increment the type refcount in tp_alloc (Python 3.8+).
    Py_DECREF(tp);
}

static int
sr_anim_py_init(PySrAnimDecoderObject* self, PyObject* args, PyObject* kwargs)
{
    if (!self->impl)
    {
        PyErr_SetString(PyExc_RuntimeError, "AnimDecoder internal state not initialized");
        return -1;
    }

    SrPyBytesView view;
    PyObject* dataObj = NULL;
    int maxEdge = 0;
    int maxWidth = 0;
    int maxHeight = 0;
    PyObject* autoTransformObj = Py_None;
    const char* pixelFormat = "bgra";

    char* kwarg_names[] = {
        (char*)"data", (char*)"maxEdge", (char*)"maxWidth", (char*)"maxHeight",
        (char*)"autoTransform", (char*)"pixelFormat", NULL
    };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|iiiOs", kwarg_names,
        &dataObj, &maxEdge, &maxWidth, &maxHeight, &autoTransformObj, &pixelFormat)
        || !view.acquire(dataObj))
    {
        return -1;
    }

    int autoTransformOverride = -1;
    if (autoTransformObj && autoTransformObj != Py_None)
    {
        int truth = PyObject_IsTrue(autoTransformObj);
        if (truth < 0)
        {
            view.release();
            return -1;
        }
        autoTransformOverride = truth ? 1 : 0;
    }

    const uint8_t* rawPtr = static_cast<const uint8_t*>(view.buf);
    const size_t rawLen = (view.len > 0) ? static_cast<size_t>(view.len) : 0u;
    bool oom = false;

    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        self->impl->init(rawPtr, rawLen, maxEdge, maxWidth, maxHeight, autoTransformOverride, pixelFormat);
    }
    catch (const std::bad_alloc&)
    {
        self->impl->close();
        oom = true;
    }
    catch (...)
    {
        self->impl->close();
    }
#else
    self->impl->init(rawPtr, rawLen, maxEdge, maxWidth, maxHeight, autoTransformOverride, pixelFormat);
#endif
    PyEval_RestoreThread(save);
    view.release();

    if (oom)
    {
        PyErr_NoMemory();
        return -1;
    }
    return 0;
}

static SrAnimSnapshot sr_anim_py_snapshot(PySrAnimDecoderObject* self)
{
    if (!self->impl)
        return SrAnimSnapshot();
    SrAnimSnapshot snap;
    PyThreadState* save = PyEval_SaveThread();
    snap = self->impl->getSnapshot();
    PyEval_RestoreThread(save);
    return snap;
}

static PyObject* sr_anim_get_is_valid(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyBool_FromLong(sr_anim_py_snapshot(self).isValid ? 1 : 0);
}
static PyObject* sr_anim_get_format(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyUnicode_FromString(sr_anim_py_snapshot(self).format.c_str());
}
static PyObject* sr_anim_get_width(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).width);
}
static PyObject* sr_anim_get_height(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).height);
}
static PyObject* sr_anim_get_orig_width(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).origWidth);
}
static PyObject* sr_anim_get_orig_height(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).origHeight);
}
static PyObject* sr_anim_get_is_animated(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyBool_FromLong(sr_anim_py_snapshot(self).isAnimated ? 1 : 0);
}
static PyObject* sr_anim_get_frame_count(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).frameCount);
}
static PyObject* sr_anim_get_loop_count(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyLong_FromLong(sr_anim_py_snapshot(self).loopCount);
}
static PyObject* sr_anim_get_error(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyUnicode_FromString(sr_anim_py_snapshot(self).error.c_str());
}
static PyObject* sr_anim_get_error_code(PySrAnimDecoderObject* self, void* closure)
{
    (void)closure;
    return PyUnicode_FromString(sr_anim_py_snapshot(self).errorCode.c_str());
}

static PyObject*
sr_anim_py_next_frame(PySrAnimDecoderObject* self, PyObject* args)
{
    (void)args;
    if (!self->impl)
        Py_RETURN_NONE;

    // Stage 1 (GIL held, mtx_ NOT held): pre-allocate thread-private PyBytes for zero-copy direct write.
    const size_t hintBytes = self->impl->expectedOutBytes();
    PyObject* pyBytes = NULL;
    uint8_t* pyBuf = NULL;
    if (hintBytes > 0 && hintBytes <= static_cast<size_t>(PY_SSIZE_T_MAX))
    {
        pyBytes = PyBytes_FromStringAndSize(NULL, static_cast<Py_ssize_t>(hintBytes));
        if (!pyBytes)
            return NULL;
        pyBuf = reinterpret_cast<uint8_t*>(PyBytes_AsString(pyBytes));
    }

    // Stage 2 (GIL released -> mtx_ acquired inside nextFrameInto -> mtx_ released).
    SrAnimFrame frame;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        frame = self->impl->nextFrameInto(pyBuf, pyBuf ? hintBytes : 0u);
    }
    catch (const std::bad_alloc&)
    {
        frame.status = SrAnimFrame::ERR;
        frame.err = "out of memory";
        frame.errorCode = "oom";
        frame.usedExternalBuf = false;
    }
    catch (...)
    {
        frame.status = SrAnimFrame::ERR;
        frame.err = "unexpected internal error";
        frame.errorCode = "io_error";
        frame.usedExternalBuf = false;
    }
#else
    frame = self->impl->nextFrameInto(pyBuf, pyBuf ? hintBytes : 0u);
#endif
    PyEval_RestoreThread(save);

    // Stage 3 (GIL held, mtx_ NOT held).
    if (frame.status == SrAnimFrame::EOF_REACHED)
    {
        Py_XDECREF(pyBytes);
        Py_RETURN_NONE;
    }

    PyObject* dataObj = NULL;
    if (frame.status == SrAnimFrame::OK && frame.usedExternalBuf && pyBytes != NULL)
    {
        dataObj = pyBytes;
        pyBytes = NULL;
    }
    else
    {
        Py_XDECREF(pyBytes);
        pyBytes = NULL;
        if (frame.status == SrAnimFrame::OK && !frame.pixels.empty())
        {
            dataObj = PyBytes_FromStringAndSize(
                reinterpret_cast<const char*>(frame.pixels.data()),
                static_cast<Py_ssize_t>(frame.pixels.size()));
            if (!dataObj)
                return NULL;
        }
        else
        {
            Py_INCREF(Py_None);
            dataObj = Py_None;
        }
    }

    PyObject* dict = Py_BuildValue(
        "{s:O,s:i,s:i,s:i,s:s,s:i,s:i,s:s,s:s}",
        "data", dataObj,
        "width", frame.width,
        "height", frame.height,
        "channels", frame.channels,
        "pixelFormat", frame.pixelFormat.c_str(),
        "durationMs", frame.durationMs,
        "frameIndex", frame.frameIndex,
        "error", frame.err.c_str(),
        "errorCode", frame.errorCode.c_str()
    );
    Py_DECREF(dataObj);
    return dict;
}

static PyObject*
sr_anim_py_set_target_size(PySrAnimDecoderObject* self, PyObject* args, PyObject* kwargs)
{
    int maxWidth = 0;
    int maxHeight = 0;
    int maxEdge = 0;
    char* kwarg_names[] = { (char*)"maxWidth", (char*)"maxHeight", (char*)"maxEdge", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|iii", kwarg_names, &maxWidth, &maxHeight, &maxEdge))
        return NULL;

    if (!self->impl)
        Py_RETURN_FALSE;

    bool ok = false;
    PyThreadState* save = PyEval_SaveThread();
    ok = self->impl->setTargetSize(maxWidth, maxHeight, maxEdge);
    PyEval_RestoreThread(save);
    return PyBool_FromLong(ok ? 1 : 0);
}

static PyObject*
sr_anim_py_reset(PySrAnimDecoderObject* self, PyObject* args)
{
    (void)args;
    if (!self->impl)
        Py_RETURN_FALSE;

    bool ok = false;
    PyThreadState* save = PyEval_SaveThread();
#if SR_HAS_EXCEPTIONS
    try
    {
        ok = self->impl->reset();
    }
    catch (...)
    {
        ok = false;
    }
#else
    ok = self->impl->reset();
#endif
    PyEval_RestoreThread(save);
    return PyBool_FromLong(ok ? 1 : 0);
}

static PyObject*
sr_anim_py_close(PySrAnimDecoderObject* self, PyObject* args)
{
    (void)args;
    if (self->impl)
    {
        PyThreadState* save = PyEval_SaveThread();
        self->impl->close();
        PyEval_RestoreThread(save);
    }
    Py_RETURN_NONE;
}

static PyObject*
sr_anim_py_enter(PySrAnimDecoderObject* self, PyObject* args)
{
    (void)args;
    Py_INCREF(self);
    return reinterpret_cast<PyObject*>(self);
}

static PyObject*
sr_anim_py_exit(PySrAnimDecoderObject* self, PyObject* args)
{
    (void)args;
    return sr_anim_py_close(self, NULL);
}

static PyGetSetDef sr_anim_py_getset[] = {
    {"isValid", (getter)sr_anim_get_is_valid, NULL, "Whether the decoder initialized cleanly and is still open.", NULL},
    {"format", (getter)sr_anim_get_format, NULL, "Detected source format string.", NULL},
    {"width", (getter)sr_anim_get_width, NULL, "Current output frame width in pixels.", NULL},
    {"height", (getter)sr_anim_get_height, NULL, "Current output frame height in pixels.", NULL},
    {"origWidth", (getter)sr_anim_get_orig_width, NULL, "Original oriented canvas width in pixels.", NULL},
    {"origHeight", (getter)sr_anim_get_orig_height, NULL, "Original oriented canvas height in pixels.", NULL},
    {"isAnimated", (getter)sr_anim_get_is_animated, NULL, "Whether the input is a multi-frame animation.", NULL},
    {"frameCount", (getter)sr_anim_get_frame_count, NULL, "Total frame count if known, else 0.", NULL},
    {"loopCount", (getter)sr_anim_get_loop_count, NULL, "Normalized loop count (0=infinite, 1=play once, N=play N times).", NULL},
    {"error", (getter)sr_anim_get_error, NULL, "Error message if initialization or reset failed.", NULL},
    {"errorCode", (getter)sr_anim_get_error_code, NULL, "Structured error code.", NULL},
    {NULL, NULL, NULL, NULL, NULL}
};

static PyMethodDef sr_anim_py_methods[] = {
    {"nextFrame", (PyCFunction)sr_anim_py_next_frame, METH_NOARGS,
     "Decode and return the next composited frame dict, or None on EOF (releases GIL)."},
    {"setTargetSize", (PyCFunction)sr_anim_py_set_target_size, METH_VARARGS | METH_KEYWORDS,
     "setTargetSize(maxWidth=0, maxHeight=0, maxEdge=0) -> bool\nDynamically update output downscale target size."},
    {"reset", (PyCFunction)sr_anim_py_reset, METH_NOARGS,
     "Reset decoder stream back to frame 0 for looping playback (releases GIL)."},
    {"close", (PyCFunction)sr_anim_py_close, METH_NOARGS,
     "Immediately release underlying decoder handles, canvas buffers, and compressed bytes (idempotent)."},
    {"__enter__", (PyCFunction)sr_anim_py_enter, METH_NOARGS, "Context manager entry."},
    {"__exit__", (PyCFunction)sr_anim_py_exit, METH_VARARGS, "Context manager exit (calls close())."},
    {NULL, NULL, 0, NULL}
};

static PyType_Slot sr_anim_py_slots[] = {
    {Py_tp_doc, (void*)"Streaming frame-by-frame animated image decoder (GIF/WebP/APNG/JXL/AVIF & static images)."},
    {Py_tp_new, (void*)sr_anim_py_new},
    {Py_tp_init, (void*)sr_anim_py_init},
    {Py_tp_dealloc, (void*)sr_anim_py_dealloc},
    {Py_tp_methods, sr_anim_py_methods},
    {Py_tp_getset, sr_anim_py_getset},
    {0, NULL}
};

PyType_Spec SrAnimDecoderSpec = {
    "sr_vulkan.AnimDecoder",
    sizeof(PySrAnimDecoderObject),
    0,
    Py_TPFLAGS_DEFAULT,
    sr_anim_py_slots
};
