#include "sr_py.h"
#include <climits>
#include <cstring>


PyMODINIT_FUNC
PyInit_sr_vulkan(void)
{
    return PyModuleDef_Init(&sr_vulkan_module);
}

static PyObject*
sr_py_init(PyObject* self, PyObject* args)
{
    if (IsInit)
    {
        return PyLong_FromLong(0);
    }
    int sts = sr_init();
    IsInit = true;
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
        sts = as_default ? sr_init_default_path(path) : sr_init_path(path);
        PyMem_Free(path);
    }
#else
    const char* path = PyUnicode_AsUTF8(rel);
    if (!path)
    {
        Py_DECREF(rel);
        PyErr_Clear();
        return -1;
    }
    sts = as_default ? sr_init_default_path(path) : sr_init_path(path);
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
    if (!IsInit) return PyLong_FromLong(-1);  
    if (IsInitSet) return PyLong_FromLong(-1);  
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
    sts = sr_set_thread_num(decodeNum, procNum, encodeNum);
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_init_set(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInit) return PyLong_FromLong(-1);
    if (IsInitSet) return PyLong_FromLong(0);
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
    sts = sr_init_set(gpuId, cpuNum);
    if (!sts) IsInitSet = true;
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
    sr_set_realcugan_syncgap(syncgap);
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
sr_py_clear(PyObject* self, PyObject* args)
{
    if (!IsInitSet)
    {
        return PyLong_FromLong(0);
    }
    sr_clear();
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
        Py_RETURN_NONE;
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
    PyObject* pyList = PyList_New(static_cast<Py_ssize_t>(models.size()));
    if (!pyList)
        return NULL;
    for (size_t i = 0; i < models.size(); ++i)
    {
        const SrModelInfo& m = models[i];
        PyObject* dict = Py_BuildValue(
            "{s:i,s:i,s:s,s:s,s:s,s:s,s:i,s:i,s:i,s:O}",
            "index", m.index,
            "ttaIndex", m.index + 1,
            "name", m.name.c_str(),
            "modelDir", m.modelDir.c_str(),
            "fileName", m.fileName.c_str(),
            "engine", sr_engine_to_string(m.engine),
            "scale", m.scale,
            "noise", m.noise,
            "prepadding", m.prepadding,
            "isBuiltin", m.isBuiltin ? Py_True : Py_False
        );
        if (!dict)
        {
            Py_DECREF(pyList);
            return NULL;
        }
        PyList_SET_ITEM(pyList, static_cast<Py_ssize_t>(i), dict);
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
sr_py_set_path(PyObject* self, PyObject* args)
{
    int sts = 0;
#if _WIN32
    PyObject* pyModelPathObj = NULL;
    if (!PyArg_ParseTuple(args, "|O", &pyModelPathObj))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }
    if (pyModelPathObj && pyModelPathObj != Py_None)
    {
        wchar_t* modelPath = PyUnicode_AsWideCharString(pyModelPathObj, NULL);
        if (!modelPath)
        {
            PyErr_Clear();
            sr_set_error("invalid path");
            Py_RETURN_NONE;
        }
        sts = sr_init_path(modelPath);
        PyMem_Free(modelPath);
        return PyLong_FromLong(sts);
    }
#else
    const char* modelPath = NULL;
    if (!PyArg_ParseTuple(args, "|z", &modelPath))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }
    if (modelPath)
    {
        sts = sr_init_path(modelPath);
        return PyLong_FromLong(sts);
    }
#endif

    sts = sr_py_init_package_path(false);
    if (sts < 0)
    {
        sr_set_error("failed to resolve default model path");
        Py_RETURN_NONE;
    }
    return PyLong_FromLong(sts);
}

static PyObject*
sr_py_remove_wait(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInitSet)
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
    sr_remove_wait(taskIds);
    return PyLong_FromLong(0);
}

static PyObject*
sr_py_remove(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInitSet)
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
    sr_remove(taskIds);
    return PyLong_FromLong(0);
}


static PyObject*
sr_py_add(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInitSet)
    {
        sr_set_error("sr_vulkan not init");
        return PyLong_FromLong(-1);
    }
    const char* b = NULL;
    Py_ssize_t size;
    int sts = 1;
    int callBack = 0;
    int modelIndex = 0;
    const char* format = NULL;
    int width = 0;
    int high = 0;
    int tileSize = 0;
    float scale = 0;

    char* kwarg_names[] = { (char*)"data",(char*)"modelIndex",(char*)"backId",(char*)"scale", (char*)"format", (char *)"tileSize", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y#iif|si", kwarg_names, &b, &size, &modelIndex, &callBack, &scale, &format, &tileSize))
    {
        PyErr_Clear();
        char* kwarg_names2[] = { (char*)"data",(char*)"modelIndex",(char*)"backId", (char*)"width", (char*)"height",(char*)"format", (char*)"tileSize", NULL};
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y#iiii|si", kwarg_names2, &b, &size, &modelIndex, &callBack, &width, &high, &format, &tileSize))
        {
            PyErr_Clear();
            sr_set_error("invalid params");
            return PyLong_FromLong(-2);
        }
    }
        
    if (!b || size <= 0 || static_cast<size_t>(size) > static_cast<size_t>(INT_MAX))
    {
        sr_set_error("invalid data");
        return PyLong_FromLong(-3);
    }
    unsigned char* data = NULL;

    PyThreadState* save;
    save = PyEval_SaveThread();
    data = (unsigned char*)malloc(static_cast<size_t>(size));
    if (!data)
    {
        PyEval_RestoreThread(save);
        sr_set_error("out of memory");
        return PyLong_FromLong(-3);
    }
    memcpy(data, b, static_cast<size_t>(size));
    sts = sr_addData(
        data,
        static_cast<unsigned int>(size),
        callBack,
        modelIndex,
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(high > 0 ? high : 0),
        scale,
        tileSize
    );
    PyEval_RestoreThread(save);

    return PyLong_FromLong(sts);
}

static PyObject*
sr_build_task_result_dict(const SrTaskResult& result, bool include_channels)
{
    PyObject* dict = NULL;
    if (include_channels)
    {
        dict = Py_BuildValue(
            "{s:y#,s:s,s:s,s:i,s:i,s:i,s:i,s:i,s:i,s:i,s:O,s:i,s:d,s:d,s:d,s:d,s:s}",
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
            "isAnimated", result.isAnimated ? Py_True : Py_False,
            "backId", result.callBack,
            "tick", result.tick,
            "decodeTick", result.decodeTick,
            "procTick", result.procTick,
            "encodeTick", result.encodeTick,
            "error", result.err.c_str()
        );
    }
    else
    {
        dict = Py_BuildValue(
            "{s:y#,s:s,s:s,s:i,s:i,s:i,s:i,s:i,s:i,s:O,s:i,s:d,s:d,s:d,s:d,s:s}",
            "data", (char*)result.out, (Py_ssize_t)result.outSize,
            "format", result.format.c_str(),
            "inFormat", result.inFormat.c_str(),
            "inWidth", result.inWidth,
            "inHeight", result.inHeight,
            "outWidth", result.outWidth,
            "outHeight", result.outHeight,
            "bitDepth", result.bitDepth,
            "modelIndex", result.modelIndex,
            "isAnimated", result.isAnimated ? Py_True : Py_False,
            "backId", result.callBack,
            "tick", result.tick,
            "decodeTick", result.decodeTick,
            "procTick", result.procTick,
            "encodeTick", result.encodeTick,
            "error", result.err.c_str()
        );
    }
    return dict;
}

static PyObject*
sr_py_process(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInitSet)
    {
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE;
    }

    Py_buffer view;
    std::memset(&view, 0, sizeof(view));
    int modelIndex = 0;
    const char* format = NULL;
    int width = 0;
    int height = 0;
    int tileSize = 0;
    float scale = 0.0f;

    char* kwarg_names[] = { (char*)"data", (char*)"modelIndex", (char*)"scale", (char*)"format", (char*)"tileSize", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y*if|si", kwarg_names, &view, &modelIndex, &scale, &format, &tileSize))
    {
        PyErr_Clear();
        char* kwarg_names2[] = { (char*)"data", (char*)"modelIndex", (char*)"width", (char*)"height", (char*)"format", (char*)"tileSize", NULL };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y*iii|si", kwarg_names2, &view, &modelIndex, &width, &height, &format, &tileSize))
        {
            PyErr_Clear();
            sr_set_error("invalid params");
            Py_RETURN_NONE;
        }
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        PyBuffer_Release(&view);
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    PyThreadState* save = PyEval_SaveThread();
    int sts = sr_process(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        modelIndex,
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(height > 0 ? height : 0),
        scale,
        tileSize,
        result
    );
    PyEval_RestoreThread(save);
    PyBuffer_Release(&view);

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
    if (!IsInitSet)
    {
        sr_set_error("sr_vulkan not init");
        Py_RETURN_NONE;
    }

    Py_buffer view;
    std::memset(&view, 0, sizeof(view));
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
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y*iiii|fiiii", kwarg_names,
        &view, &width, &height, &channels, &modelIndex, &scale, &outWidth, &outHeight, &bitDepth, &tileSize))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0)
    {
        PyBuffer_Release(&view);
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    PyThreadState* save = PyEval_SaveThread();
    int sts = sr_process_raw(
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
    PyEval_RestoreThread(save);
    PyBuffer_Release(&view);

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
    Py_buffer view;
    std::memset(&view, 0, sizeof(view));
    const char* format = "";
    int width = 0;
    int height = 0;

    char* kwarg_names[] = { (char*)"data", (char*)"format", (char*)"width", (char*)"height", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "y*|zii", kwarg_names, &view, &format, &width, &height))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    if (!view.buf || view.len <= 0 || static_cast<size_t>(view.len) > static_cast<size_t>(INT_MAX))
    {
        PyBuffer_Release(&view);
        sr_set_error("invalid data");
        Py_RETURN_NONE;
    }

    SrTaskResult result;
    PyThreadState* save = PyEval_SaveThread();
    int sts = sr_convert(
        static_cast<const unsigned char*>(view.buf),
        static_cast<unsigned int>(view.len),
        format,
        static_cast<unsigned long>(width > 0 ? width : 0),
        static_cast<unsigned long>(height > 0 ? height : 0),
        result
    );
    PyEval_RestoreThread(save);
    PyBuffer_Release(&view);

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
sr_py_get_info(PyObject* self, PyObject* args)
{
    if (!IsInit)
    {
        Py_RETURN_NONE;
    }
    int gpu_count = ncnn::get_gpu_count();
    PyObject* pyList = PyList_New(gpu_count);
    if (gpu_count <= 0)
    {
        return pyList;
    }
    for (int i = 0; i < gpu_count; i++)
    {
        const char* name = ncnn::get_gpu_info(i).device_name();
        PyObject* item = Py_BuildValue("s", name);
        PyList_SetItem(pyList, i, item);
    }
    return pyList;
}


static PyObject*
sr_py_get_gpu_core(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInit)
    {
        return PyLong_FromLong(0);
    }
    int gpuId = 0;
    char* kwarg_names[] = { (char*)"gpuId", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|i", kwarg_names, &gpuId))
    {
        PyErr_Clear();
        sr_set_error("invalid params");
        Py_RETURN_NONE;
    }

    int gpu_count = ncnn::get_gpu_count();
    if (gpu_count <= 0)
    {
        return PyLong_FromLong(0);
    }
    if (gpuId < 0 || gpuId >= gpu_count) {
        return PyLong_FromLong(0);
    }

    int gpu_queue_count = ncnn::get_gpu_info(gpuId).compute_queue_count();
    return PyLong_FromLong(gpu_queue_count);
}

static PyObject*
sr_py_get_cpu_core(PyObject* self, PyObject* args)
{
    if (!IsInit)
    {
        return PyLong_FromLong(0);
    }
    int cpu_queue_count = ncnn::get_cpu_count();
    return PyLong_FromLong(cpu_queue_count);
}


// Deprecated: legacy tuple-returning interface; use sr_py_load2() instead.
static PyObject*
sr_py_load(PyObject* self, PyObject* args, PyObject* kwargs)
{
    if (!IsInitSet) 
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
    if (!IsInitSet)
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
    if (!IsInit)
    {
        return PyLong_FromLong(0);
    }
    //Py_ssize_t block = 0;
    //char* kwarg_names[] = { (char*)"block", NULL };
    //if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|i", kwarg_names, &block))
    //    Py_RETURN_NONE;
    IsInit = false;
    IsInitSet = false;
    PyThreadState* save;
    save = PyEval_SaveThread();
    int sts = sr_stop();
    PyEval_RestoreThread(save);
    return PyLong_FromLong(sts);
}


static PyObject*
sr_py_version(PyObject* self, PyObject* args)
{
    PyObject* data = Py_BuildValue("s", Version);
    return data;
}
