<?php

use App\Http\Controllers\DashboardController;
use Illuminate\Support\Facades\Route;

Route::get('/', [DashboardController::class, 'index'])
    ->name('dashboard');

Route::prefix('dashboard')->group(function () {
    // Monitoring & kontrol
    Route::get('latest', [DashboardController::class, 'latest'])
        ->name('dashboard.latest');
    Route::get('history', [DashboardController::class, 'history'])
        ->name('dashboard.history');
    Route::get('events', [DashboardController::class, 'events'])
        ->name('dashboard.events');
    Route::post('control', [DashboardController::class, 'control'])
        ->name('dashboard.control');

    // Box & item
    Route::post('scan', [DashboardController::class, 'scan'])
        ->name('dashboard.scan');
    Route::post('items', [DashboardController::class, 'saveItem'])
        ->name('dashboard.items');
    Route::get('boxes', [DashboardController::class, 'listBoxes'])
        ->name('dashboard.boxes.index');
    Route::post('boxes/bulk', [DashboardController::class, 'createBoxesBulk'])
        ->name('dashboard.boxes.bulk');
    Route::put('boxes/{uid}', [DashboardController::class, 'updateBox'])
        ->name('dashboard.boxes.update');
    Route::get('boxes/{uid}/validate', [DashboardController::class, 'validateBox'])
        ->name('dashboard.boxes.validate');

    // Transaksi pengiriman
    Route::post('shipments', [DashboardController::class, 'createShipment'])
        ->name('dashboard.shipments.store');
    Route::get('shipments', [DashboardController::class, 'listShipments'])
        ->name('dashboard.shipments.index');
    Route::get('shipments/latest', [DashboardController::class, 'latestShipment'])
        ->name('dashboard.shipments.latest');
    Route::get('shipments/{id}', [DashboardController::class, 'getShipment'])
        ->name('dashboard.shipments.show');
    Route::put('shipments/{id}', [DashboardController::class, 'updateShipment'])
        ->name('dashboard.shipments.update');
});
